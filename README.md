# Luma-1 State

A VST3 / AU plugin that keeps the Luma-1's state inside a DAW project. **Save from Luma-1** reads the
Luma-1's sounds, pattern memory and current pattern into the project; **Restore to Luma-1** sends them
back. It makes no sound and passes no audio or MIDI.

<img src="docs/screenshot.png" alt="The Luma-1 State window after Save: the MIDI port, Save and Restore, what Restore sends, and the saved firmware, pattern file, current pattern and the 10 sounds" width="560">

## What it saves

- **The 10 sounds the Luma-1 plays now** (its STAGING bank, bank `0xFF`) with their names, and the voice
  bank's name.
- **The pattern RAM**: the 8 KB Z-80 RAM image (`0xA000`–`0xBFFF`), which includes every pattern, the chains
  and the **current pattern**. That pattern is byte 2 of the image (`0xA002`, binary 0–99, LM-1 ROM v3.1),
  so the Luma-1 needs no firmware change to report it.

The SD card is never read or written: Save and Restore only touch what the Luma-1 has loaded.

## How it works

- **In the project.** The DAW asks each plugin for its state when the project is saved and hands it back
  when the project opens (VST3 `getState`/`setState`, AU `ClassInfo`; JUCE's `getStateInformation` /
  `setStateInformation`). The plugin's state is a gzipped JUCE ValueTree, about 100 KB for a full kit.
  It goes wherever the project goes, including Save As and templates.
- **Straight to the Luma-1.** The plugin opens the Luma-1's USB MIDI port (named `Luma-1`) itself, not
  through the DAW: DAWs don't pass SysEx to and from plugins reliably. The port is opened only
  while Save or Restore runs.
- **Save** asks for the firmware version (to check the Luma-1 answers), the voice bank name, the 10
  sounds one at a time, then the pattern RAM.
- **Restore** sends the bank name and the sounds (in Luma.tools' Write Bank order, 0.4 s apart), then the
  pattern RAM. Writing the pattern RAM restarts the Z-80, so the plugin waits 3 s, then sends Bank Select
  0 + Program Change for the saved pattern on the Luma-1's MIDI channel. It finishes by reading the RAM
  again to check the pattern. Restore takes about 10 seconds.
- Opening a project never sends anything. Restore asks first. Save asks first when the project already
  has a saved state.
- **Restore: Sounds / Patterns** chooses what Restore sends. The choice is stored with the project.

## What the Luma-1 needs

- **SysEx over USB** turned on (MENU 85).
- **Firmware 0.948 or later** to select the pattern with Program Change, and **MENU 79 "MIDI Prog Change"**
  set to 01. Without them everything else is restored. The plugin then says which pattern the Luma-1 is on
  and how to fix it.
- **CHAIN off**: the firmware ignores pattern select while CHAIN is on or while recording.

## The window

The MIDI port (a port called "Luma-1" is chosen automatically), Save and Restore, Restore Sounds /
Patterns, progress, a status line, and what's saved in the project: when it was saved, with which firmware,
the pattern file and current pattern, the voice bank, and each sound's name and size.

## Notes

- **Windows**: usually only one program can have a MIDI port open. If the DAW has the Luma-1 enabled as a
  MIDI device (or Luma.tools is open), the plugin can't open it and says so. Turn the Luma-1 off in the
  DAW's MIDI settings while saving or restoring. Windows MIDI Services on current Windows 11 shares ports.
- **Ableton Live** has no slot for MIDI-only plugins, so Luma-1 State is an instrument that makes no sound.
  Put it on any MIDI track. In Logic it goes in an instrument slot.
- **Sample bytes**: sounds are sent exactly as Luma.tools' Write Bank sends them, working around the
  firmware's SysEx quirks: the receiver counts one byte more than it gets, so the last byte of each sound
  becomes the Luma-1's own (0). TOM and CONGA can't take exactly 16384 bytes through SysEx, so they are sent
  one byte short; the firmware fills them to 16 KB.
- The `0xA002` address is from LM-1 ROM v3.1 (`LM131ALL.BIN`), the ROM the Luma-1 runs.

## Installing

Download the zip for your system from [Releases](../../releases).

- **macOS**: copy `VST3/Luma-1 State.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and `AU/Luma-1 State.component`
  to `~/Library/Audio/Plug-Ins/Components/`. The builds aren't signed yet, so macOS blocks them until you
  clear the download flag:

  ```bash
  xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Luma-1 State.vst3" ~/Library/Audio/Plug-Ins/Components/"Luma-1 State.component"
  ```

- **Windows**: copy `VST3\Luma-1 State.vst3` to `C:\Program Files\Common Files\VST3\`. Windows may warn
  that the file isn't signed.

Then rescan plugins in the DAW. The standalone app is in `Standalone`.

Pushing a tag such as `v1.0` builds both systems in GitHub Actions and publishes the release.

## Building

Needs CMake 3.22+, a C++17 compiler (Xcode on macOS, Visual Studio 2022 on Windows) and JUCE 8 in
`deps/JUCE`:

```bash
git clone --depth 1 --branch 8.0.17-security https://github.com/juce-framework/JUCE.git deps/JUCE
```

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build
```

On macOS this builds universal (Apple Silicon + Intel) VST3, AU and a standalone app, and copies the
plugins to `~/Library/Audio/Plug-Ins` (turn that off with `-DLUMA_COPY_PLUGINS=OFF`).
`.github/workflows/build.yml` builds and tests on macOS and Windows in GitHub Actions.

For other people's Macs the plugins must be signed with an Apple Developer ID and notarized, or macOS
blocks them. Windows builds should be code-signed to avoid SmartScreen warnings.

## Tests

```bash
./build/LumaStateTests_artefacts/Release/LumaStateTests
```

```bash
./build/LumaStateE2E_artefacts/Release/LumaStateE2E ~/Library/Audio/Plug-Ins/VST3/"Luma-1 State.vst3" ~/Library/Audio/Plug-Ins/Components/"Luma-1 State.component"
```

- **LumaStateTests** (also `ctest`):
  - Every SysEx message the plugin builds is compared byte for byte with what Luma.tools' own JavaScript
    builds (`Tests/golden.json`, made by `node Tests/make_golden.js ../luma-tools-main/public/luma1/js`).
  - Every sample length in every slot is checked against a fake Luma-1 that receives SysEx like the
    firmware (`Tests/FakeLuma.cpp`: the +1 count, multiple-of-7 merging, the 32 KB hang, the Z-80 restart).
  - Save / Restore, MENU 79 off, sounds or patterns only, an empty slot, no reply and Stop are checked
    against the same fake.
- **LumaStateE2E** (macOS):
  - The fake Luma-1 runs on virtual CoreMIDI ports called "Luma-1".
  - The plugin's processor and window run in the test: Save is clicked, the state is kept as a project
    would keep it, and Restore is clicked in a new instance and confirmed. The test then checks the fake
    has the original sounds and patterns on the saved pattern.
  - The built VST3 and AU are loaded the way a DAW loads them, and their state is saved and reloaded.
- `auval -v aumu L1st Lmtl` and [pluginval](https://github.com/Tracktion/pluginval) at strictness 10 pass.

## Licence

AGPLv3 (see `LICENSE` and `COPYING`), as JUCE is used under its AGPLv3 licence.
