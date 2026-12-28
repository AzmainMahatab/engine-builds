//! Ruffle as a core of libretro. It plays a film (`.swf`) or a bundle of Ruffle, and shows it nothing but its own
//! files. It keeps no states, and has no network.

mod content;
mod game;
mod keys;
mod retro;

use std::cell::{Cell, RefCell};
use std::ffi::{CStr, OsStr, c_char, c_uint, c_void};
use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};
use std::ptr;

use anyhow::{Result, ensure};
use ruffle_core::events::PlayerEvent;

use game::{FRAMES_PER_SECOND, Game, Pointed, SAMPLE_RATE, SAMPLES};
use retro::{Environment, InputPoll, InputState, Sample, Samples, Video};

/// The functions that the front end has given.
#[derive(Clone, Copy, Default)]
struct Front {
    environment: Option<Environment>,
    video: Option<Video>,
    samples: Option<Samples>,
    input_poll: Option<InputPoll>,
    input_state: Option<InputState>,
}

thread_local! {
    static FRONT: Cell<Front> = Cell::default();
    static GAME: RefCell<Option<Game>> = const { RefCell::new(None) };
}

fn change_front(change: impl FnOnce(&mut Front)) {
    let mut front = FRONT.get();
    change(&mut front);
    FRONT.set(front);
}

fn with_game<T>(work: impl FnOnce(&mut Game) -> T) -> Option<T> {
    GAME.with_borrow_mut(|game| game.as_mut().map(work))
}

/// # Safety
///
/// `data` must point to what libretro defines for `question`.
unsafe fn ask<T>(question: c_uint, data: &mut T) -> bool {
    let ask = FRONT.get().environment;
    ask.is_some_and(|ask| unsafe { ask(question, ptr::from_mut(data).cast()) })
}

#[unsafe(no_mangle)]
extern "C" fn retro_api_version() -> c_uint {
    retro::API_VERSION
}

#[unsafe(no_mangle)]
extern "C" fn retro_set_environment(environment: Environment) {
    change_front(|front| front.environment = Some(environment));
}

#[unsafe(no_mangle)]
extern "C" fn retro_set_video_refresh(video: Video) {
    change_front(|front| front.video = Some(video));
}

#[unsafe(no_mangle)]
extern "C" fn retro_set_audio_sample(_: Sample) {}

#[unsafe(no_mangle)]
extern "C" fn retro_set_audio_sample_batch(samples: Samples) {
    change_front(|front| front.samples = Some(samples));
}

#[unsafe(no_mangle)]
extern "C" fn retro_set_input_poll(poll: InputPoll) {
    change_front(|front| front.input_poll = Some(poll));
}

#[unsafe(no_mangle)]
extern "C" fn retro_set_input_state(state: InputState) {
    change_front(|front| front.input_state = Some(state));
}

#[unsafe(no_mangle)]
extern "C" fn retro_set_controller_port_device(_: c_uint, _: c_uint) {}

#[unsafe(no_mangle)]
extern "C" fn retro_init() {
    // Why without the adapter: OpenGL ES cannot copy out of a buffer, and wgpu calls its other way an error each time.
    let wanted = "warn,wgpu_hal::gles::adapter=off";
    // An error means that the front end has set one up already.
    let _ = tracing_subscriber::fmt()
        .with_env_filter(tracing_subscriber::EnvFilter::new(wanted))
        .with_ansi(false)
        .with_writer(std::io::stderr)
        .try_init();
}

#[unsafe(no_mangle)]
extern "C" fn retro_deinit() {}

#[unsafe(no_mangle)]
unsafe extern "C" fn retro_get_system_info(info: *mut retro::SystemInfo) {
    const VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), "\0");
    let about = retro::SystemInfo {
        library_name: c"Ruffle".as_ptr(),
        library_version: VERSION.as_ptr().cast(),
        valid_extensions: c"swf|ruf".as_ptr(),
        need_fullpath: true,
        block_extract: true,
    };
    unsafe { info.write(about) }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn retro_get_system_av_info(info: *mut retro::SystemAvInfo) {
    let (width, height) = with_game(|game| game.size()).unwrap_or((1, 1));
    let about = retro::SystemAvInfo {
        base_width: width,
        base_height: height,
        max_width: width,
        max_height: height,
        aspect_ratio: width as f32 / height as f32,
        frames_per_second: FRAMES_PER_SECOND.into(),
        sample_rate: SAMPLE_RATE.into(),
    };
    unsafe { info.write(about) }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn retro_load_game(info: *const retro::GameInfo) -> bool {
    let opened = unsafe { info.as_ref() }
        .filter(|info| !info.path.is_null())
        .map(|info| unsafe { open(info.path) });
    match opened {
        Some(Ok(game)) => {
            GAME.set(Some(game));
            true
        }
        Some(Err(error)) => {
            eprintln!("{error:#}");
            false
        }
        None => false,
    }
}

/// # Safety
///
/// `path` must be a text, and the functions of the front end must be set.
unsafe fn open(path: *const c_char) -> Result<Game> {
    let as_path = |text: *const c_char| unsafe {
        PathBuf::from(OsStr::from_bytes(CStr::from_ptr(text).to_bytes()))
    };
    let mut format = retro::PIXELS_XRGB8888;
    let mut saves: *const c_char = ptr::null();
    let mut keyboard = retro::KeyboardCallback { callback: key };
    unsafe {
        ensure!(
            ask(retro::SET_PIXEL_FORMAT, &mut format),
            "the front end cannot show the colours"
        );
        ensure!(
            ask(retro::GET_SAVE_DIRECTORY, &mut saves) && !saves.is_null(),
            "the front end has no folder for saves"
        );
        if !ask(retro::SET_KEYBOARD_CALLBACK, &mut keyboard) {
            eprintln!("the front end has no keyboard");
        }
    }
    Game::open(Path::new(&as_path(path)), &as_path(saves))
}

unsafe extern "C" fn key(is_down: bool, key: c_uint, character: u32, modifiers: u16) {
    let character = char::from_u32(character).filter(|character| !character.is_control());
    let Some(key_of_game) = keys::describe(key, character) else {
        return;
    };
    with_game(|game| {
        if !is_down {
            return game.tell(PlayerEvent::KeyUp { key: key_of_game });
        }
        game.tell(PlayerEvent::KeyDown { key: key_of_game });
        if let Some(code) = keys::in_text(key, modifiers) {
            game.tell(PlayerEvent::TextControl { code });
        } else if let Some(codepoint) = character {
            game.tell(PlayerEvent::TextInput { codepoint });
        }
    });
}

#[unsafe(no_mangle)]
unsafe extern "C" fn retro_run() {
    let front = FRONT.get();
    let (Some(video), Some(samples), Some(input_poll), Some(input_state)) = (
        front.video,
        front.samples,
        front.input_poll,
        front.input_state,
    ) else {
        return;
    };
    let mut sound = [0; SAMPLES];
    let shown = with_game(|game| {
        let (width, height) = game.size();
        unsafe { input_poll() };
        let state = |device, id| unsafe { input_state(0, device, 0, id) };
        let place = |id, side: u32| {
            let part = (f64::from(state(retro::DEVICE_POINTER, id)) + 32_767.0) / 65_534.0;
            part.clamp(0.0, 1.0) * f64::from(side)
        };
        game.point(Pointed {
            at: (
                place(retro::POINTER_X, width),
                place(retro::POINTER_Y, height),
            ),
            left: state(retro::DEVICE_POINTER, retro::POINTER_PRESSED) != 0,
            right: state(retro::DEVICE_MOUSE, retro::MOUSE_RIGHT) != 0,
        });
        (width, height, game.go_on(&mut sound), game.wants_end())
    });
    let Some((width, height, picture, wants_end)) = shown else {
        return;
    };
    let rows = picture.as_ref().map_or(ptr::null(), |rows| rows.as_ptr());
    unsafe {
        video(rows.cast::<c_void>(), width, height, width as usize * 4);
        samples(sound.as_ptr(), SAMPLES / 2);
        if wants_end && let Some(environment) = front.environment {
            environment(retro::SHUTDOWN, ptr::null_mut());
        }
    }
}

#[unsafe(no_mangle)]
extern "C" fn retro_reset() {}

#[unsafe(no_mangle)]
extern "C" fn retro_unload_game() {
    if let Some(game) = GAME.take() {
        game.save();
    }
}

#[unsafe(no_mangle)]
extern "C" fn retro_load_game_special(_: c_uint, _: *const retro::GameInfo, _: usize) -> bool {
    false
}

#[unsafe(no_mangle)]
extern "C" fn retro_get_region() -> c_uint {
    retro::REGION_NTSC
}

#[unsafe(no_mangle)]
extern "C" fn retro_serialize_size() -> usize {
    0
}

#[unsafe(no_mangle)]
extern "C" fn retro_serialize(_: *mut c_void, _: usize) -> bool {
    false
}

#[unsafe(no_mangle)]
extern "C" fn retro_unserialize(_: *const c_void, _: usize) -> bool {
    false
}

#[unsafe(no_mangle)]
extern "C" fn retro_cheat_reset() {}

#[unsafe(no_mangle)]
extern "C" fn retro_cheat_set(_: c_uint, _: bool, _: *const c_char) {}

#[unsafe(no_mangle)]
extern "C" fn retro_get_memory_data(_: c_uint) -> *mut c_void {
    ptr::null_mut()
}

#[unsafe(no_mangle)]
extern "C" fn retro_get_memory_size(_: c_uint) -> usize {
    0
}
