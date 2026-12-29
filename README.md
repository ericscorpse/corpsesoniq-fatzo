# FATZO for Akai MPC

A transwave synth for Akai MPC standalones. Under the panel is an emulated Ensoniq Fizmo: its processor, 48-voice sound chip and effects chip, running the original operating system. The buttons, knobs, lamps and display are wired to that system, so it works the way the keyboard did.

![The FATZO panel](docs/screenshot.png)

*(Picture drawn by the SDK's preview tool, with the values the plugin shows on preset 1.)*

## You need the OS file

FATZO makes no sound without the Fizmo OS 1.10 update, `Ensoniq FIZMO OS v1.10 flash update.zip` (457 KB), which Ensoniq published for owners. It is not included here. Gizmo's page says [where to look for it](https://github.com/zerosize-audio/gizmo#get-the-os).

Put it in the plugin's `Content/ROMs` folder. Leave it zipped.

## Install

1. MPC OS 3.10.1 or later: Preferences > Enhancements (Beta), turn on **Enable Enhancements** and **External Plugin Support**.
2. Install from the Open MPC Plugin Manager, or unzip the download and copy the `Corpsesoniq - VST - FATZO` folder into `VST2 Plugins` on your drive.
3. Put the OS zip in `Corpsesoniq - VST - FATZO/Content/ROMs`.
4. **Restart the MPC**, then load FATZO on a track. Save your work first: plugins run inside the MPC software, and a crash can take it down.

If the display says `ADD THE OS ZIP`, it did not find the file.

## Playing it

- **Presets:** double-tap the display for all 64, or use Bank, - and +.
- **Edit knobs** follow the preset, sound and oscillator you are editing.
- **The five Realtime knobs** are the performance controls. 0 is the preset as it was stored.
- **Saving:** press **Save** twice. Your sounds go to `Content/Saved` and stay there across updates.
- **Projects** remember the preset, the Realtime knobs and the volume. Other edits are lost unless you save them with Save.
- **Q-Links**, one group at a time: Realtime 1-4; Attack, Decay, Sustain, Release; Cutoff, Resonance, Filter Amount; Realtime 5.
- After you change a preset, give it a moment. The original OS needs about a third of a second to load one.

## What works where

| | |
|---|---|
| MPC One Gen 2 (64-bit), MPC OS 3.11 | Developed and tested on this. About 20% of one core with 24 voices |
| Gen 1 MPCs and Force (32-bit) | Built and tested in emulation only. **Untested on hardware**, and may be too slow |

If the MPC can't keep up, FATZO goes silent and the display says `TOO SLOW`.

**Not in this version:** audio input (so the vocoder presets have nothing to work on), SysEx import and export, tempo sync to the MPC.

## How close is the sound?

The keyboard played its waves from a 4 MB ROM that was never part of an update, and no copy is used here. FATZO plays Gizmo's replacement: generated audio, with settings fitted to recordings and wavetables of the instrument. Gizmo's author measured it at about 98% against real notes from five factory presets. A few rhythm waves and the drum noise are further off.

## Credits

- **[Gizmo](https://github.com/zerosize-audio/gizmo) by zerosize-audio** (MIT) is the emulator, and nearly all of the hard work. If you want this in a DAW, get it there.
- This project adds the MPC plugin, the touch panel, saved sounds and the port to the MPC's processors.
- Panel art: Corpsesoniq (AI-generated, then edited).

## Building

You need Akai's [MPC Plugin Builder SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk) 1.2, Rust 1.94 or newer with the `aarch64-unknown-linux-gnu` and `armv7-unknown-linux-gnueabihf` targets, and Python with Pillow and numpy if you want to redraw the skin.

```sh
# in the SDK folder
git clone https://github.com/ericscorpse/corpsesoniq-fatzo plugins/FATZO
git apply plugins/FATZO/sdk-link-engine.patch      # lets the SDK link a prebuilt engine library
plugins/FATZO/build_engine.sh
python3 tools/build.py plugins/FATZO
```

`engine/examples/make_wave_rom.rs` regenerates `Content/gizmo-wave-rom.bin`. `skin-src/make_skin.py` redraws the panel.

## Licence

MIT, see [LICENSE](LICENSE). Everything else inside is listed in [Content/THIRD-PARTY-LICENSES.txt](Content/THIRD-PARTY-LICENSES.txt).

FATZO is an independent project. It is not affiliated with or endorsed by Ensoniq or its successors, Akai Professional or inMusic. Ensoniq and Fizmo are trademarks of their owners and are used only to say what this emulates.
