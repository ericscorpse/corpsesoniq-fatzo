//! Generates Content/gizmo-wave-rom.bin with Gizmo's own synthesis. It reads the wave directory from your OS file;
//! the audio is computed, not copied from Ensoniq.
//!     cargo run --release --example make_wave_rom -- "<OS zip>" ../Content/gizmo-wave-rom.bin
use gizmo_core::{os_image, wave_rom};
fn main() {
    let a: Vec<String> = std::env::args().collect();
    let f = os_image::load(&std::fs::read(&a[1]).unwrap()).unwrap();
    let t = std::time::Instant::now();
    let r = wave_rom::synthesize(&f).unwrap();
    println!("synth {:?}, {} words", t.elapsed(), r.len());
    std::fs::write(&a[2], r.iter().flat_map(|x| x.to_be_bytes()).collect::<Vec<_>>()).unwrap();
    println!("dump reads back the same: {}", wave_rom::from_dump(&std::fs::read(&a[2]).unwrap()).unwrap() == r);
}
