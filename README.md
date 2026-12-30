<img src="Resources/Icon/icon-big.png" width="128" alt="">

# 581

A native recording studio for macOS and Windows, built for guitarists. C++17 and JUCE 9.

**Status: early.** It records, edits and mixes audio, runs VST3 effects and instruments, and has instruments of its own. It has guitar amps and pedals, take comping, and tempo changes that recordings can follow. [Documentation/MILESTONES.md](Documentation/MILESTONES.md) lists exactly what exists.

The amps and effects also come as a separate app and plugin, **581 Amps**, for just plugging in and playing: [see below](#581-amps).

![The arrangement and console](Documentation/Images/arrangement.png)

![The Mix tab, with buses, sends and a VCA](Documentation/Images/mixer.png)

![A VST3 effect open on a track](Documentation/Images/plugins.png)

## What works today

- Recording onto any number of armed tracks, mono or stereo, as 16-bit, 24-bit or 32-bit float WAV
- Overdubs placed using the round-trip latency the driver reports, with a manual offset for interfaces that report it wrongly
- A full mixer: buses, buses into buses, sends before or after the fader, VCA faders, polarity, and plugins on every channel including the master
- Automation of level, pan, mute, sends and any plugin setting, drawn on the track or recorded from the faders
- 581 Pro EQ: eight bands over a live spectrum, each stereo, left, right, mid or side, and able to move with the sound
- 581 Tube EQ, and three compressors with their own character: FET (fast and aggressive), Opto (smooth) and Bus (glue)
- 581 Guitar Amp: five channels from clean to djent, a modelled tone stack and power stage, five cabinets, a movable mic and a noise gate
- 581 Dual Amp: two Neural Amp Modeler (`.nam`) captures side by side, each with its own impulse response, tone, pan and level
- 581 Drive Pedal (overdrive, clear drive, distortion, fuzz, boost), Modulation (chorus, flanger, phaser, tremolo, vibrato) and Wah
- 581 Cabinet: loads your own impulse responses and keeps them in the session
- 581 Bass Rig: clean, compressed lows under a driven top end, with gate, tone controls and cabinets
- A tuner for guitar and bass, from 4 to 8 strings and down to drop A
- Simple built-in EQ, compressor, gate, delay, reverb and limiter
- Clip editing: move, trim, split, duplicate, fades, crossfades, clip gain and reverse, with undo for everything
- Takes: record round a loop, then drag across the best parts of each pass
- Speed and pitch for any recording, on their own or together, up to matching the song's tempo
- Tempo and time signature changes anywhere in the song, which recordings can follow
- Sidechains for the built-in compressors and gate, and for VST3 plugins that have a sidechain input
- Tempo, time signature, snap, metronome, count-in and seamless looping
- Import of WAV, AIFF, FLAC, MP3, Ogg and MIDI files, by dragging them in
- Instrument tracks: your VST3 instruments, or the built-in synth, electric piano, drums and sampler
- MIDI recording from any keyboard, and a note editor with velocity and quantize
- VST3 effects on every track and bus: up to eight each, with their own windows, live monitoring, automatic delay compensation, and settings saved in the session
- 581 Amps: the same amps and effects as an app of their own, and as a plugin for other DAWs
- Core Audio on macOS; ASIO and WASAPI on Windows
- A docked console, or a full-window mixer on the **Mix** tab (F2 and F3 switch views)
- A transport bar you can keep at the top or bottom
- Plugins shared between processor cores, so heavy songs play without dropouts
- Autosave every minute, earlier versions to go back to, and unsaved work offered back after a crash
- Recovery when an interface is unplugged, and recovery of takes after a crash
- A **Master** page (F4): loudness in LUFS, true peak, spectrum, stereo picture, and a finished song to compare with at matched loudness
- Five themes and a designer for your own, on the **Look** button: colours, panel material, fader caps, knobs, LED or smooth meters, VU meters, wood, channel width, and an interface size from 80% to 200%
- 581 Multiband, Imager and Maximizer for the master
- Sessions that save, reopen and copy with their audio
- Export to WAV, AIFF, FLAC and MP3, several at once, as a whole song or as stems

![Writing drums in the note editor](Documentation/Images/notes.png)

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
2. Click **+ Audio**, choose its input, and press **R** on the track.
3. Press record. Space stops, and Space again plays.

To add an amp or effect, click **FX** on the track and choose a plugin. Your recording stays clean, so you can change the sound later.

To hear yourself through 581, press **I** on the track. Use headphones.

## Mix

1. Click **+ Bus** and choose **Reverb bus**.
2. Open the **Mix** tab. On each track, click **+ Send**, pick the reverb, and drag across the send to set how much.
3. To group tracks, add a plain bus and choose it as each track's output. It's the button above the fader.

To automate a fader, press **W** on the channel, press play and move it. Press **A** on a track to see the line: click to add a point, drag to move it, right-click to remove it. The button beside **A** chooses what the line controls, including any plugin setting.

![Automation on a track](Documentation/Images/automation.png)

## Master and export

1. Open the **Master** page (F4) and click **Add mastering chain**. You get an EQ, bus compressor, multiband, imager and maximizer, ready to adjust.
2. Click **Load a song** and pick a finished song you like. While playing, switch between **Before**, **After** and **Reference**. With **Match loudness** on, all three play equally loud.
3. Play the whole song. Turn up **Loudness** in the maximizer until the big number is where you want it.
4. Click **Export**, tick the formats you want, and choose stems too if someone else is mixing.

![The Master page](Documentation/Images/master.png)

## Change the look

Click **Look** and pick a theme. Change any colour or option and it becomes **My Theme**, which 581 remembers. **Save Theme As** makes a file you can share.

![Four of the themes](Documentation/Images/themes.png)

## Guitar

1. Plug straight into your interface and record a clean signal.
2. Click **FX** on the track and choose **581 Guitar Amp**. Start from a preset, then set **Gain** and the tone controls.
3. Add **581 Drive Pedal**, then right-click it in the console and choose **Move up** to put it before the amp. The **Tighten an amp** preset suits low tunings.

To use your own cabinet, set the amp's **Cabinet** to **None**, add **581 Cabinet** after it and drop in an impulse response.

![581 Guitar Amp](Documentation/Images/guitar.png)

## 581 Amps

Every 581 amp and effect in one window, as an app of its own, a VST3 and, on a Mac, an Audio Unit for Logic Pro and GarageBand.

![581 Amps with two captured amps and two cabinets](Documentation/Images/amps.png)

1. Open **581 Amps**. Click **Settings** in the yellow bar, choose your interface and untick **Mute audio input**. It starts muted so that a laptop's own microphone can't howl.
2. Pick a rig from the menu at the top, or press **+** to add amps and effects one at a time.
3. Click a block to open it, click its light to switch it off, and drag it to change the order.

For captured amps, choose the **Dual NAM, wide** rig. Load or drop a `.nam` file and an impulse response on each side. The **<** and **>** buttons step through the other files in the same folder.

**Save rig** puts everything in one file, with the amps and cabinets inside it, ready to share.

## Takes, speed and tempo

- **Takes:** set a loop, arm the track and record. Each time round becomes a take. Click the take count on the track, then drag across the parts you want to hear.
- **Speed and pitch:** right-click a clip and choose **Speed and pitch**.
- **Tempo changes:** right-click the ruler where the change should happen.
- **Sidechain:** right-click a compressor in the console, choose **Sidechain: listen to**, and pick a track such as the kick.

## Bass and tuning

Click **Tuner** (or press T) and play: it listens to your input directly, so nothing needs arming. Pick a tuning to see each string's target.

For bass, record a direct signal, click **FX** on the track and choose **581 Bass Rig**. Start from a preset, set **Drive**, then use **Split** to choose how much of the bottom stays clean.

![581 Bass Rig](Documentation/Images/bass.png)

![581 Pro EQ](Documentation/Images/proeq.png)

## Make a drum part

1. Click **+ Instrument** and choose **581 Drums**, or a drum plugin of your own.
2. Double-click the track to add a bar, then click in the note editor to write hits.
3. Press **L** to loop it and Space to play.

To play it live instead, press **R** on the track and use a MIDI keyboard or pads, or click **Keys** for one on the screen.

## Shortcuts

| Key | Action |
|---|---|
| Space, Enter, R | Play or stop, return to start, record |
| L, C, T | Loop, metronome, tuner |
| S, D, Delete | Split at the playhead, duplicate, delete |
| Ctrl/Cmd + Z, Shift + Z | Undo, redo |
| Ctrl/Cmd + X, C, V, A | Cut, copy, paste, select all |
| Left, Right | Nudge clips by the snap step |
| Ctrl/Cmd + Up, Down | Clip gain |
| F2, F3, F4 | Arrange, Mix, Master |
| Alt while dragging | Ignore snap |
| Ctrl/Cmd + wheel | Zoom |

## Documentation

- [Building and installing](Documentation/BUILDING.md)
- [Architecture](Documentation/ARCHITECTURE.md)
- [Compatibility](Documentation/COMPATIBILITY.md)
- [Testing](Documentation/TESTING.md)
- [Milestones](Documentation/MILESTONES.md)
- [Licences](LICENSES.md)
