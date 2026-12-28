//! A running game: Ruffle without a window, whose picture is read back.

use std::any::Any;
use std::cell::Cell;
use std::path::Path;
use std::rc::Rc;
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::time::{Duration, Instant};

use anyhow::{Context, Result, anyhow};
use ruffle_core::backend::audio::{
    AudioBackend, AudioMixer, DecodeError, RegisterError, SoundHandle, SoundInstanceHandle,
    SoundStreamInfo, SoundTransform, swf,
};
use ruffle_core::backend::navigator::NullExecutor;
use ruffle_core::backend::ui::FontDefinition;
use ruffle_core::config::Letterbox;
use ruffle_core::events::{MouseButton, PlayerEvent};
use ruffle_core::external::FsCommandProvider;
use ruffle_core::font::{DefaultFont, FontFileData};
use ruffle_core::{
    FloatDuration, LoadBehavior, Player, PlayerBuilder, ViewportDimensions,
    impl_audio_mixer_backend,
};
use ruffle_frontend_utils::backends::storage::DiskStorageBackend;
use ruffle_render::quality::StageQuality;
use ruffle_render_wgpu::backend::WgpuRenderBackend;
use ruffle_render_wgpu::target::TextureTarget;
use ruffle_render_wgpu::wgpu;
use ruffle_video_software::backend::SoftwareVideoBackend;

use crate::content::{ADDRESS, Content, Navigator};

pub const SAMPLE_RATE: u32 = 44_100;
pub const FRAMES_PER_SECOND: u32 = 60;
/// Both channels of the sound for one picture.
pub const SAMPLES: usize = (SAMPLE_RATE / FRAMES_PER_SECOND) as usize * 2;

/// How many pixels the shorter side of the picture has at least.
///
/// Why: a film consists of shapes, so it can be drawn larger than it was made. Each picture is read back, which takes
/// longer the larger it is.
const SHORT_SIDE: u32 = 720;
/// What every OpenGL ES 3 can draw.
const LONGEST_SIDE: u32 = 2048;

/// The most time that is made up for by leaving pictures out, so that at least some are drawn on the slowest device.
const MOST_BEHIND: Duration = Duration::from_millis(100);

/// The font of Android for Japanese, Chinese and Korean. The first in the file is the Japanese one.
const ANDROID_FONT: &str = "/system/fonts/NotoSansCJK-Regular.ttc";
const FONT_NAME: &str = "Noto Sans CJK JP";

type Renderer = WgpuRenderBackend<TextureTarget>;

pub struct Game {
    player: Arc<Mutex<Player>>,
    executor: NullExecutor,
    size: (u32, u32),
    pointed: Pointed,
    wants_end: Rc<Cell<bool>>,
    /// How much longer the last pictures took than they are shown.
    behind: Duration,
}

/// Where the player points, in pixels of the picture, and what is pressed.
#[derive(Clone, Copy, Default, PartialEq)]
pub struct Pointed {
    pub at: (f64, f64),
    pub left: bool,
    pub right: bool,
}

impl Game {
    pub fn open(path: &Path, saves: &Path) -> Result<Self> {
        let content = Content::open(path)?;
        let first = content.first_film()?;
        let options = content.options();
        let mut executor = NullExecutor::new();
        let base = options.base.clone().unwrap_or_else(|| first.clone());
        let navigator = Navigator::new(Rc::new(content), base, executor.spawner());
        let wants_end = Rc::new(Cell::new(false));

        let address = options.spoof_url.map_or(ADDRESS.to_owned(), String::from);
        let mut builder = PlayerBuilder::new()
            .with_navigator(navigator)
            .with_renderer(renderer()?)
            .with_audio(Mixer {
                mixer: AudioMixer::new(2, SAMPLE_RATE),
            })
            .with_video(SoftwareVideoBackend::new())
            .with_storage(Box::new(DiskStorageBackend::new(saves.to_owned())))
            .with_fs_commands(Box::new(Commands(wants_end.clone())))
            .with_autoplay(true)
            .with_letterbox(options.letterbox.unwrap_or(Letterbox::On))
            .with_quality(options.quality.unwrap_or(StageQuality::High))
            .with_align(
                options.align.unwrap_or_default(),
                options.force_align.unwrap_or_default(),
            )
            .with_scale_mode(
                options.scale.unwrap_or_default(),
                options.force_scale.unwrap_or_default(),
            )
            .with_load_behavior(options.load_behavior.unwrap_or(LoadBehavior::Streaming))
            .with_page_url(Some(address.clone()))
            .with_spoofed_url(Some(address))
            .with_player_version(options.player_version)
            .with_player_runtime(options.player_runtime.unwrap_or_default())
            .with_frame_rate(options.frame_rate);
        if let Some(longest) = options.max_execution_duration {
            builder = builder.with_max_execution_duration(longest);
        }
        let player = builder.build();

        let made_for = Rc::new(Cell::new(None));
        {
            let made_for = made_for.clone();
            let mut player = lock(&player);
            add_font(&mut player);
            player.fetch_root_movie(
                first.into(),
                options.parameters,
                Box::new(move |header| {
                    let stage = header.stage_size();
                    let (width, height) = (stage.width(), stage.height());
                    made_for.set(Some((width.to_pixels(), height.to_pixels())));
                }),
            );
        }
        // All files are here, so nothing in it has to wait.
        executor.run();
        let made_for = made_for.get().context("the file is no film of Flash")?;
        let (size, scale_factor) = larger(made_for);
        lock(&player).set_viewport_dimensions(ViewportDimensions {
            width: size.0,
            height: size.1,
            scale_factor,
        });
        Ok(Self {
            player,
            executor,
            size,
            pointed: Pointed::default(),
            wants_end,
            behind: Duration::ZERO,
        })
    }

    pub fn size(&self) -> (u32, u32) {
        self.size
    }

    pub fn wants_end(&self) -> bool {
        self.wants_end.get()
    }

    pub fn tell(&self, event: PlayerEvent) {
        lock(&self.player).handle_event(event);
    }

    pub fn point(&mut self, pointed: Pointed) {
        let before = std::mem::replace(&mut self.pointed, pointed);
        let (x, y) = pointed.at;
        if before.at != pointed.at {
            self.tell(PlayerEvent::MouseMove { x, y });
        }
        for (button, was, is) in [
            (MouseButton::Left, before.left, pointed.left),
            (MouseButton::Right, before.right, pointed.right),
        ] {
            match (was, is) {
                (false, true) => self.tell(PlayerEvent::MouseDown {
                    x,
                    y,
                    button,
                    index: None,
                }),
                (true, false) => self.tell(PlayerEvent::MouseUp { x, y, button }),
                _ => {}
            }
        }
    }

    /// Goes on by one picture, and returns it as BGRX when it is another than before.
    ///
    /// Why some are left out: the front end asks for each in turn, so on a slow device the game and its sound would slow
    /// down with the pictures.
    pub fn go_on(&mut self, sound: &mut [i16; SAMPLES]) -> Option<Vec<u8>> {
        let began = Instant::now();
        let picture = self.next_picture(sound, self.behind.is_zero());
        let shown_for = Duration::from_secs(1) / FRAMES_PER_SECOND;
        self.behind = (self.behind + began.elapsed())
            .saturating_sub(shown_for)
            .min(MOST_BEHIND);
        picture
    }

    fn next_picture(&mut self, sound: &mut [i16; SAMPLES], has_time: bool) -> Option<Vec<u8>> {
        self.executor.run();
        let mut player = lock(&self.player);
        player.tick(FloatDuration::from_secs(1.0 / f64::from(FRAMES_PER_SECOND)));
        if let Some(Mixer { mixer }) = <dyn Any>::downcast_mut(player.audio_mut()) {
            mixer.mix(sound);
        }
        if !has_time || !player.needs_render() {
            return None;
        }
        player.render();
        let renderer = <dyn Any>::downcast_mut::<Renderer>(player.renderer_mut())?;
        let mut pixels = renderer.capture_frame()?.into_raw();
        for pixel in pixels.as_chunks_mut::<4>().0 {
            pixel.swap(0, 2);
        }
        Some(pixels)
    }

    pub fn save(&self) {
        lock(&self.player).flush_shared_objects();
    }
}

fn lock(player: &Mutex<Player>) -> MutexGuard<'_, Player> {
    player.lock().unwrap_or_else(PoisonError::into_inner)
}

/// Why OpenGL first: in the sandbox that this is made for, Vulkan would need services of the system.
fn renderer() -> Result<Renderer> {
    let open = |backend| {
        WgpuRenderBackend::for_offscreen((1, 1), backend, wgpu::PowerPreference::HighPerformance)
    };
    open(wgpu::Backends::GL)
        .or_else(|error| {
            eprintln!("no OpenGL: {error}");
            open(wgpu::Backends::VULKAN)
        })
        .map_err(|error| anyhow!("the graphics chip cannot be used: {error}"))
}

/// The size to draw in, and how much larger that is.
fn larger((width, height): (f64, f64)) -> ((u32, u32), f64) {
    let (short, long) = (width.min(height).max(1.0), width.max(height).max(1.0));
    let wanted = (f64::from(SHORT_SIDE) / short).max(1.0);
    let scale = wanted.min(f64::from(LONGEST_SIDE) / long);
    let side = |side: f64| (side * scale).round().max(1.0) as u32;
    ((side(width), side(height)), scale)
}

/// For text that brings no font of its own.
fn add_font(player: &mut Player) {
    let Ok(data) = std::fs::read(ANDROID_FONT) else {
        return;
    };
    player.register_device_font(FontDefinition::FontFile {
        name: FONT_NAME.to_owned(),
        is_bold: false,
        is_italic: false,
        data: FontFileData::new(data),
        index: 0,
    });
    for font in [
        DefaultFont::Sans,
        DefaultFont::Serif,
        DefaultFont::Typewriter,
        DefaultFont::JapaneseGothic,
        DefaultFont::JapaneseGothicMono,
        DefaultFont::JapaneseMincho,
    ] {
        player.set_default_font(font, vec![FONT_NAME.to_owned()]);
    }
}

struct Mixer {
    mixer: AudioMixer,
}

impl AudioBackend for Mixer {
    impl_audio_mixer_backend!(mixer);

    fn play(&mut self) {}

    fn pause(&mut self) {}
}

struct Commands(Rc<Cell<bool>>);

impl FsCommandProvider for Commands {
    fn on_fs_command(&self, command: &str, _args: &str) -> bool {
        if command == "quit" {
            self.0.set(true);
        }
        matches!(command, "quit" | "fullscreen")
    }
}
