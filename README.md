<img src="Resources/Icon/icon-big.png" width="128" alt="">

# 581

A native recording studio for macOS and Windows, built for guitarists. C++17 and JUCE 9.

**Status: early.** It records, overdubs, plays back and mixes down audio, and runs VST3 effects. It has no MIDI, instruments or clip editing yet; [Documentation/MILESTONES.md](Documentation/MILESTONES.md) lists exactly what exists.

![The arrangement and console](Documentation/Images/arrangement.png)

![A VST3 effect open on a track](Documentation/Images/plugins.png)

## What works today

- Recording onto any number of armed tracks, mono or stereo, as 16-bit, 24-bit or 32-bit float WAV
- Overdubs placed using the round-trip latency the driver reports, with a manual offset for interfaces that report it wrongly
- A console with level, pan, mute, solo, input monitoring and metering per track, plus a master fader
- VST3 effects on every track: up to eight each, with their own windows, live monitoring, automatic delay compensation, and settings saved in the session
- Core Audio on macOS; ASIO and WASAPI on Windows
- A docked console, or a full-window mixer on the **Mix** tab (F2 and F3 switch views)
- A transport bar you can keep at the top or bottom
- Recovery when an interface is unplugged, and recovery of takes after a crash
- Sessions that save, reopen and copy with their audio; mix export to WAV

## Get it

Open **Actions**, choose **Windows and engine tests** or **macOS**, open the newest successful run and download:

| Artifact | Contents |
|---|---|
| `581-macOS-Release` | DMG for Intel and Apple Silicon |
| `581-Windows-Release` | Installer and portable zip |
| `...-Debug` | Debug builds for troubleshooting |

These builds aren't signed with a paid developer certificate, so macOS and Windows warn on first launch. [Documentation/BUILDING.md](Documentation/BUILDING.md#first-launch) explains how to open them.

### Build it on your own Mac

With Xcode or Apple's Command Line Tools installed, paste this into Terminal:

```sh
git clone https://github.com/chrishreds581/Studio-Daw.git ~/581 && bash ~/581/build-on-mac.sh
```

It builds and tests the app and opens `581.dmg`. Use `bash ~/581/build-on-mac.sh xcode` to work in Xcode instead.

## Make a recording

1. Open **Audio Settings** and choose your interface.
2. Click **+ Add Track**, choose its input, and press **R** on the track.
3. Press record. Space stops, and Space again plays.

To add an amp or effect, click **FX** on the track and choose a plugin. Your recording stays clean, so you can change the sound later.

To hear yourself through 581, press **I** on the track. Use headphones.

## Documentation

- [Building and installing](Documentation/BUILDING.md)
- [Architecture](Documentation/ARCHITECTURE.md)
- [Compatibility](Documentation/COMPATIBILITY.md)
- [Testing](Documentation/TESTING.md)
- [Milestones](Documentation/MILESTONES.md)
- [Licences](LICENSES.md)
