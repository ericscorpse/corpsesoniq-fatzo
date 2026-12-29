//! C interface around Gizmo's emulation core, for the MPC plugin.
//! Every entry point catches panics: one must never reach the MPC application.
use gizmo_core::{machine::Machine, os_image, panel::Led, params, settings, wave_rom};
use std::panic::{AssertUnwindSafe, catch_unwind};

pub struct Fizmo {
    m: Machine,
    dead: bool,
}

fn guard<R>(f: &mut Fizmo, fallback: R, body: impl FnOnce(&mut Machine) -> R) -> R {
    if f.dead {
        return fallback;
    }
    match catch_unwind(AssertUnwindSafe(|| body(&mut f.m))) {
        Ok(r) => r,
        Err(_) => {
            f.dead = true;
            fallback
        }
    }
}

/// Builds and boots the instrument from an OS file (zip, MIDI file or 1 MB image).
/// Returns null if the file is not a Fizmo OS. Slow: never call it on the audio thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_new(os: *const u8, len: usize, rom: *const u8, rom_len: usize, user: *const u8, user_len: usize) -> *mut Fizmo {
    std::panic::set_hook(Box::new(|_| {}));
    let bytes = unsafe { std::slice::from_raw_parts(os, len) };
    let rom = unsafe { std::slice::from_raw_parts(rom, rom_len) };
    let user = if user_len == 0 { &[][..] } else { unsafe { std::slice::from_raw_parts(user, user_len) } };
    let made = catch_unwind(|| {
        let mut flash = os_image::load(bytes).ok()?;
        // Presets saved on the panel in an earlier session.
        if user.len() == os_image::USER_AREA.len() {
            flash[os_image::USER_AREA].copy_from_slice(user);
        }
        // Generated in advance: doing it here would load every core of the MPC for seconds.
        let rom = wave_rom::from_dump(rom)?;
        let mut m = Machine::new(flash, rom);
        m.boot().then(|| Box::new(Fizmo { m, dead: false }))
    });
    made.ok().flatten().map_or(std::ptr::null_mut(), Box::into_raw)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_free(f: *mut Fizmo) {
    if !f.is_null() {
        drop(unsafe { Box::from_raw(f) });
    }
}

/// Renders `n` stereo frames (at most 64) into two separate buffers.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_render(f: *mut Fizmo, l: *mut f32, r: *mut f32, n: usize) {
    let n = n.min(64);
    let mut a = [[0.0f32; 2]; 64];
    guard(unsafe { &mut *f }, (), |m| m.render(&mut a[..n]));
    for (i, x) in a[..n].iter().enumerate() {
        unsafe {
            *l.add(i) = x[0];
            *r.add(i) = x[1];
        }
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_midi(f: *mut Fizmo, b: *const u8, n: usize) {
    let bytes = unsafe { std::slice::from_raw_parts(b, n) };
    guard(unsafe { &mut *f }, (), |m| m.midi(bytes));
}

/// Moves a front-panel knob to a 10-bit position.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_knob(f: *mut Fizmo, n: u32, pos: u32) {
    guard(unsafe { &mut *f }, (), |m| m.knob(n as usize, pos as u16));
}

/// 1 when a preset chosen now also gets its own effect.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_ready(f: *mut Fizmo) -> i32 {
    guard(unsafe { &mut *f }, 0, |m| m.takes_effects().into())
}

/// Preset the OS is playing, 0 to 63.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_preset(f: *mut Fizmo) -> i32 {
    guard(unsafe { &mut *f }, 0, |m| m.preset() as i32)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_voices(f: *mut Fizmo) -> i32 {
    guard(unsafe { &mut *f }, 0, |m| m.voices() as i32)
}

/// 1 if the emulator hit an internal error and went silent.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_dead(f: *mut Fizmo) -> i32 {
    unsafe { (*f).dead.into() }
}

/// Presses or releases a front-panel button.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_button(f: *mut Fizmo, n: u32, down: i32) {
    guard(unsafe { &mut *f }, (), |m| m.button(n as u8, down != 0));
}

/// Copies the area with the user's saved presets if it has changed since the last call. Returns 1 if it did.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_saved(f: *mut Fizmo, out: *mut u8) -> i32 {
    guard(unsafe { &mut *f }, 0, |m| {
        if !m.board.flash_dirty {
            return 0;
        }
        m.board.flash_dirty = false;
        let area = &m.board.flash[os_image::USER_AREA];
        unsafe { std::ptr::copy_nonoverlapping(area.as_ptr(), out, area.len()) };
        1
    })
}

/// What the front panel shows. The layout is shared with Fatzo.cpp.
#[repr(C)]
pub struct PanelView {
    pub digits: [u8; 4],
    pub leds: [u8; 32],
    /// Value behind each of the panel's 17 edit knobs, in the order of `KNOBS` in Fatzo.cpp.
    pub knobs: [i16; 17],
    pub wave: i16,
    pub sound: i16,
    pub osc: i16,
    pub preset: i16,
    pub name: [u8; 17],
}

fn find(id: u8) -> &'static params::Param {
    params::all().find(|p| p.id == id).expect("known parameter")
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn fizmo_view(f: *mut Fizmo, out: *mut PanelView) -> i32 {
    guard(unsafe { &mut *f }, 0, |m| {
        let v = unsafe { &mut *out };
        v.digits = m.panel.digits;
        for (o, l) in v.leds.iter_mut().zip(&m.panel.leds) {
            *o = match l { Led::Off => 0, Led::On => 1, Led::Flash => 2 };
        }
        let lit = |n: usize| m.panel.leds[n] == Led::On;
        let sound = usize::from(m.preset_field(0)).min(3);
        let osc = usize::from(!lit(6));
        // The envelope, the filter's Amount, the mix and the speed follow the panel's lamps.
        let env: u8 = if lit(14) { 32 } else if lit(12) { 16 } else { 0 };
        let get = |id: u8| m.value(sound, osc, find(id));
        let set = |n: usize| m.setting(&settings::SETTINGS[n]);
        v.wave = m.wave(sound, osc) as i16;
        v.knobs = [
            get(14), get(27), get(18), get(79 + env), get(85 + env), get(86 + env), get(87 + env), get(12), get(13),
            v.wave, get(58), get(32), get(33),
            if lit(27) { get(34) | 0x4000 } else { get(36) },
            get(if lit(2) { 70 } else { 128 }),
            set(if lit(16) { settings::REVERB_MIX } else { settings::FX_MIX }),
            0,
        ];
        (v.sound, v.osc, v.preset) = (sound as i16, osc as i16, m.preset() as i16);
        v.name = [0; 17];
        for (o, c) in v.name.iter_mut().zip(m.preset_name().bytes().take(16)) {
            *o = c;
        }
        1
    })
}
