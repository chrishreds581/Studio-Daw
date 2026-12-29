<img src="Resources/Icon/icon-big.png" width="128" alt="">

# StudioForge Pro

A native recording studio for macOS and Windows, built for guitarists. C++17 and JUCE 9.

**Status: Milestone 1 of 10.** It records, overdubs, plays back and mixes down audio. It has no plugin hosting, MIDI, clip editing or effects yet; [Documentation/MILESTONES.md](Documentation/MILESTONES.md) lists exactly what exists.

![The arrangement and console](Documentation/Images/arrangement.png)

## What works today

- Recording onto any number of armed tracks, mono or stereo, as 16-bit, 24-bit or 32-bit float WAV
- Overdubs placed using the round-trip latency the driver reports, with a manual offset for interfaces that report it wrongly
- A console with level, pan, mute, solo, input monitoring and metering per track, plus a master fader
- Core Audio on macOS; ASIO and WASAPI on Windows
- A docked console, or a full-window mixer on the **Mix** tab (F2 and F3 switch views)
- A transport bar you can keep at the top or bottom
- Recovery when an interface is unplugged, and recovery of takes after a crash
- Sessions that save, reopen and copy with their audio; mix export to WAV

## Get it

Open the newest successful run under **Actions > Build** and download:

| Artifact | Contents |
|---|---|
| `StudioForgePro-macOS-Release` | DMG for Intel and Apple Silicon |
| `StudioForgePro-Windows-Release` | Installer and portable zip |
| `...-Debug` | Debug builds for troubleshooting |

These builds aren't signed with a paid developer certificate, so macOS and Windows warn on first launch. [Documentation/BUILDING.md](Documentation/BUILDING.md#first-launch) explains how to open them.

## Make a recording

1. Open **Audio Settings** and choose your interface.
2. Click **+ Add Track**, choose its input, and press **R** on the track.
3. Press record. Space stops, and Space again plays.

To hear yourself through StudioForge, press **I** on the track. Use headphones.

## Documentation

- [Building and installing](Documentation/BUILDING.md)
- [Architecture](Documentation/ARCHITECTURE.md)
- [Compatibility](Documentation/COMPATIBILITY.md)
- [Testing](Documentation/TESTING.md)
- [Milestones](Documentation/MILESTONES.md)
- [Licences](LICENSES.md)
