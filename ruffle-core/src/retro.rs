//! What this core uses of `libretro.h`.

use std::ffi::{c_char, c_uint, c_void};

pub const API_VERSION: c_uint = 1;
pub const REGION_NTSC: c_uint = 0;

pub const DEVICE_MOUSE: c_uint = 2;
pub const DEVICE_POINTER: c_uint = 6;
pub const MOUSE_RIGHT: c_uint = 3;
pub const POINTER_X: c_uint = 0;
pub const POINTER_Y: c_uint = 1;
pub const POINTER_PRESSED: c_uint = 2;

pub const SHUTDOWN: c_uint = 7;
pub const SET_PIXEL_FORMAT: c_uint = 10;
pub const SET_KEYBOARD_CALLBACK: c_uint = 12;
pub const GET_SAVE_DIRECTORY: c_uint = 31;

pub const PIXELS_XRGB8888: c_uint = 1;

pub const WITH_SHIFT: u16 = 1;
pub const WITH_CTRL: u16 = 2;

pub type Environment = unsafe extern "C" fn(c_uint, *mut c_void) -> bool;
pub type Video = unsafe extern "C" fn(*const c_void, c_uint, c_uint, usize);
pub type Sample = unsafe extern "C" fn(i16, i16);
pub type Samples = unsafe extern "C" fn(*const i16, usize) -> usize;
pub type InputPoll = unsafe extern "C" fn();
pub type InputState = unsafe extern "C" fn(c_uint, c_uint, c_uint, c_uint) -> i16;

#[repr(C)]
pub struct KeyboardCallback {
    pub callback: unsafe extern "C" fn(bool, c_uint, u32, u16),
}

#[repr(C)]
pub struct SystemInfo {
    pub library_name: *const c_char,
    pub library_version: *const c_char,
    pub valid_extensions: *const c_char,
    pub need_fullpath: bool,
    pub block_extract: bool,
}

#[repr(C)]
pub struct GameInfo {
    pub path: *const c_char,
    pub data: *const c_void,
    pub size: usize,
    pub meta: *const c_char,
}

#[repr(C)]
pub struct SystemAvInfo {
    pub base_width: c_uint,
    pub base_height: c_uint,
    pub max_width: c_uint,
    pub max_height: c_uint,
    pub aspect_ratio: f32,
    pub frames_per_second: f64,
    pub sample_rate: f64,
}
