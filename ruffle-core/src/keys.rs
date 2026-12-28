//! The keys of libretro (`RETROK_*`) as those of Ruffle.

use std::ffi::c_uint;

use ruffle_core::events::{
    KeyDescriptor, KeyLocation, LogicalKey, NamedKey, PhysicalKey, TextControlCode,
};

use crate::retro;

/// The numbers of libretro for the keys that write nothing.
mod known {
    use std::ffi::c_uint;

    pub const BACKSPACE: c_uint = 8;
    pub const RETURN: c_uint = 13;
    pub const DELETE: c_uint = 127;
    pub const KP_ENTER: c_uint = 271;
    pub const RIGHT: c_uint = 275;
    pub const LEFT: c_uint = 276;
    pub const HOME: c_uint = 278;
    pub const END: c_uint = 279;
}

/// `None` for a key that Ruffle does not know.
pub fn describe(key: c_uint, character: Option<char>) -> Option<KeyDescriptor> {
    let (physical_key, name, key_location) = named(key).or_else(|| written(key))?;
    let logical_key = match (name, character.or_else(|| char::from_u32(key))) {
        (Some(name), _) => LogicalKey::Named(name),
        (None, Some(character)) => LogicalKey::Character(character),
        (None, None) => LogicalKey::Unknown,
    };
    Some(KeyDescriptor {
        physical_key,
        logical_key,
        key_location,
    })
}

type Known = (PhysicalKey, Option<NamedKey>, KeyLocation);

fn named(key: c_uint) -> Option<Known> {
    use KeyLocation::{Left, Right, Standard};
    let (physical, name, location) = match key {
        known::BACKSPACE => (PhysicalKey::Backspace, NamedKey::Backspace, Standard),
        9 => (PhysicalKey::Tab, NamedKey::Tab, Standard),
        known::RETURN => (PhysicalKey::Enter, NamedKey::Enter, Standard),
        19 => (PhysicalKey::Pause, NamedKey::Pause, Standard),
        27 => (PhysicalKey::Escape, NamedKey::Escape, Standard),
        known::DELETE => (PhysicalKey::Delete, NamedKey::Delete, Standard),
        known::KP_ENTER => (
            PhysicalKey::NumpadEnter,
            NamedKey::Enter,
            KeyLocation::Numpad,
        ),
        273 => (PhysicalKey::ArrowUp, NamedKey::ArrowUp, Standard),
        274 => (PhysicalKey::ArrowDown, NamedKey::ArrowDown, Standard),
        known::RIGHT => (PhysicalKey::ArrowRight, NamedKey::ArrowRight, Standard),
        known::LEFT => (PhysicalKey::ArrowLeft, NamedKey::ArrowLeft, Standard),
        277 => (PhysicalKey::Insert, NamedKey::Insert, Standard),
        known::HOME => (PhysicalKey::Home, NamedKey::Home, Standard),
        known::END => (PhysicalKey::End, NamedKey::End, Standard),
        280 => (PhysicalKey::PageUp, NamedKey::PageUp, Standard),
        281 => (PhysicalKey::PageDown, NamedKey::PageDown, Standard),
        282 => (PhysicalKey::F1, NamedKey::F1, Standard),
        283 => (PhysicalKey::F2, NamedKey::F2, Standard),
        284 => (PhysicalKey::F3, NamedKey::F3, Standard),
        285 => (PhysicalKey::F4, NamedKey::F4, Standard),
        286 => (PhysicalKey::F5, NamedKey::F5, Standard),
        287 => (PhysicalKey::F6, NamedKey::F6, Standard),
        288 => (PhysicalKey::F7, NamedKey::F7, Standard),
        289 => (PhysicalKey::F8, NamedKey::F8, Standard),
        290 => (PhysicalKey::F9, NamedKey::F9, Standard),
        291 => (PhysicalKey::F10, NamedKey::F10, Standard),
        292 => (PhysicalKey::F11, NamedKey::F11, Standard),
        293 => (PhysicalKey::F12, NamedKey::F12, Standard),
        300 => (PhysicalKey::NumLock, NamedKey::NumLock, Standard),
        301 => (PhysicalKey::CapsLock, NamedKey::CapsLock, Standard),
        302 => (PhysicalKey::ScrollLock, NamedKey::ScrollLock, Standard),
        303 => (PhysicalKey::ShiftRight, NamedKey::Shift, Right),
        304 => (PhysicalKey::ShiftLeft, NamedKey::Shift, Left),
        305 => (PhysicalKey::ControlRight, NamedKey::Control, Right),
        306 => (PhysicalKey::ControlLeft, NamedKey::Control, Left),
        307 => (PhysicalKey::AltRight, NamedKey::Alt, Right),
        308 => (PhysicalKey::AltLeft, NamedKey::Alt, Left),
        319 => (PhysicalKey::ContextMenu, NamedKey::ContextMenu, Standard),
        _ => return None,
    };
    Some((physical, Some(name), location))
}

/// The keys that write something.
fn written(key: c_uint) -> Option<Known> {
    const LETTERS: [PhysicalKey; 26] = [
        PhysicalKey::KeyA,
        PhysicalKey::KeyB,
        PhysicalKey::KeyC,
        PhysicalKey::KeyD,
        PhysicalKey::KeyE,
        PhysicalKey::KeyF,
        PhysicalKey::KeyG,
        PhysicalKey::KeyH,
        PhysicalKey::KeyI,
        PhysicalKey::KeyJ,
        PhysicalKey::KeyK,
        PhysicalKey::KeyL,
        PhysicalKey::KeyM,
        PhysicalKey::KeyN,
        PhysicalKey::KeyO,
        PhysicalKey::KeyP,
        PhysicalKey::KeyQ,
        PhysicalKey::KeyR,
        PhysicalKey::KeyS,
        PhysicalKey::KeyT,
        PhysicalKey::KeyU,
        PhysicalKey::KeyV,
        PhysicalKey::KeyW,
        PhysicalKey::KeyX,
        PhysicalKey::KeyY,
        PhysicalKey::KeyZ,
    ];
    const NUMBERS: [PhysicalKey; 10] = [
        PhysicalKey::Digit0,
        PhysicalKey::Digit1,
        PhysicalKey::Digit2,
        PhysicalKey::Digit3,
        PhysicalKey::Digit4,
        PhysicalKey::Digit5,
        PhysicalKey::Digit6,
        PhysicalKey::Digit7,
        PhysicalKey::Digit8,
        PhysicalKey::Digit9,
    ];
    const PAD: [PhysicalKey; 15] = [
        PhysicalKey::Numpad0,
        PhysicalKey::Numpad1,
        PhysicalKey::Numpad2,
        PhysicalKey::Numpad3,
        PhysicalKey::Numpad4,
        PhysicalKey::Numpad5,
        PhysicalKey::Numpad6,
        PhysicalKey::Numpad7,
        PhysicalKey::Numpad8,
        PhysicalKey::Numpad9,
        PhysicalKey::NumpadDecimal,
        PhysicalKey::NumpadDivide,
        PhysicalKey::NumpadMultiply,
        PhysicalKey::NumpadSubtract,
        PhysicalKey::NumpadAdd,
    ];
    let standard = |physical| Some((physical, None, KeyLocation::Standard));
    let at = |first: c_uint| (key - first) as usize;
    match key {
        97..=122 => standard(LETTERS[at(97)]),
        48..=57 => standard(NUMBERS[at(48)]),
        256..=270 => Some((PAD[at(256)], None, KeyLocation::Numpad)),
        32 => standard(PhysicalKey::Space),
        39 => standard(PhysicalKey::Quote),
        44 => standard(PhysicalKey::Comma),
        45 => standard(PhysicalKey::Minus),
        46 => standard(PhysicalKey::Period),
        47 => standard(PhysicalKey::Slash),
        59 => standard(PhysicalKey::Semicolon),
        61 => standard(PhysicalKey::Equal),
        91 => standard(PhysicalKey::BracketLeft),
        92 => standard(PhysicalKey::Backslash),
        93 => standard(PhysicalKey::BracketRight),
        96 => standard(PhysicalKey::Backquote),
        _ => None,
    }
}

/// What a key does in a field for text.
pub fn in_text(key: c_uint, modifiers: u16) -> Option<TextControlCode> {
    use TextControlCode as Does;
    let shift = modifiers & retro::WITH_SHIFT != 0;
    let ctrl = modifiers & retro::WITH_CTRL != 0;
    Some(match (key, ctrl, shift) {
        (known::RETURN | known::KP_ENTER, _, _) => Does::Enter,
        (97, true, _) => Does::SelectAll,
        (99, true, _) => Does::Copy,
        (118, true, _) => Does::Paste,
        (120, true, _) => Does::Cut,
        (known::BACKSPACE, true, _) => Does::BackspaceWord,
        (known::BACKSPACE, false, _) => Does::Backspace,
        (known::DELETE, true, _) => Does::DeleteWord,
        (known::DELETE, false, _) => Does::Delete,
        (known::LEFT, true, true) => Does::SelectLeftWord,
        (known::LEFT, true, false) => Does::MoveLeftWord,
        (known::LEFT, false, true) => Does::SelectLeft,
        (known::LEFT, false, false) => Does::MoveLeft,
        (known::RIGHT, true, true) => Does::SelectRightWord,
        (known::RIGHT, true, false) => Does::MoveRightWord,
        (known::RIGHT, false, true) => Does::SelectRight,
        (known::RIGHT, false, false) => Does::MoveRight,
        (known::HOME, true, true) => Does::SelectLeftDocument,
        (known::HOME, true, false) => Does::MoveLeftDocument,
        (known::HOME, false, true) => Does::SelectLeftLine,
        (known::HOME, false, false) => Does::MoveLeftLine,
        (known::END, true, true) => Does::SelectRightDocument,
        (known::END, true, false) => Does::MoveRightDocument,
        (known::END, false, true) => Does::SelectRightLine,
        (known::END, false, false) => Does::MoveRightLine,
        _ => return None,
    })
}
