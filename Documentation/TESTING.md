# Testing

`StudioForgeTests` runs the real engine, disk thread and WAV files through simulated audio devices. No sound card is needed, and results can be checked sample by sample.

| Area | What must hold |
|---|---|
| Recording | Bit-exact at 44.1, 48, 96 and 192 kHz with 32, 333, 1024 and 2048-sample buffers; 16 and 24-bit within one step |
| Inputs | The chosen physical input is recorded even when others are disabled |
| Playback | Sample-exact while the buffer size changes; correct after seeking |
| Latency | An overdub through a simulated 733-sample round trip lines up exactly |
| Mixing | Level, pan, mute, solo and master give the expected gains; export equals playback |
| Clicks | Stopping fades out |
| Transport races | Record then stop inside one buffer, and recording while playback fades out, both behave |
| Slow disk | Lost audio is reported and later audio keeps its position |
| Device loss | The take is kept, a substitute is used, and the original device returns |
| Crash | A process killed while recording leaves a recoverable take |
| Sessions | Reopening restores everything; damaged files are refused |
| Real-time safety | No allocation in engine callbacks (Linux also checks `malloc`) |
| Plugins | A real VST3 is found, loaded, saved, reopened and exported; one that crashes during scanning does no harm; tracks stay sample-exact with 1000 samples of plugin latency; recordings stay clean |
| Editing | Every operation gives the right samples; crossfades, reversed clips and loops are checked sample by sample; undo and redo restore the document exactly |
| Takes | Passes round a loop become takes at the right samples; hundreds of random choices of parts never leave a gap or a click |
| Sidechain | The compressor hears the other track and nothing else does, lined up to the sample behind plugin latency; a real VST3 with a sidechain input is driven too |
| Tempo changes | Bars, clicks, notes and MIDI files stay exact across changes of tempo and time signature |
| Speed and pitch | Length is exact, pitch lands within a few cents, and notes keep their level |
| Guitar gear | The tone stack matches the circuit; distortion that folds back is more than 80 dB down; every preset at a sensible level; impulse responses are applied exactly and come back with the session |
| Captured amps | Real `.nam` files of four kinds load and play; each side is exactly its own amp and cabinet; other sample rates sound the same and line up; damaged files are refused; amps change during playback without a pause |
| 581 Amps | Every rig plays at a sensible level; blocks are moved, added and removed at random while playing; rigs and DAW sessions come back sounding the same; the finished VST3 is loaded and compared with the app |
| Click | On every beat; a one-bar count-in lasts exactly one bar |
| Conversion | Sample-rate conversion errors and aliases are below -100 dB |
| Instruments | Every built-in preset sounds, stops and reopens; notes start on the exact sample and in tune; nothing hangs; live playing is recorded in time |
| Routing | Buses, nested buses, sends, solo, VCAs and polarity give the exact expected samples; with plugins on tracks, buses, effect returns and the master everything still lines up to the sample, live and exported |
| Automation | Level, pan, mute, send, VCA, master and plugin curves act at the right moment behind latency and inside loops; fader moves are recorded, replayed and undone |
| Built-in effects | Every preset at every rate stays finite and recovers from bad input; EQ bands, compressor levels, gate, limiter ceiling, delay times and reverb decay are measured |
| Studio effects | Pro and Tube EQ filters stay within about 1 dB of the analogue curves up to 20 kHz; dynamic, mid and side bands and knob moves are checked; compressor ratios are measured; distortion that folds back is below -60 dB; the bass rig keeps the fundamental at any drive |
| Tuner | Every string of every tuning within half a cent, at three sample rates, with overtones, decay and noise |
| Loudness | The EBU Tech 3341 and 3342 signals tried read within tolerance at four sample rates; true peak finds levels between samples |
| Mastering effects | The multiband is flat when idle and at any mix; the imager never changes the mono sum; the maximizer holds true peaks under its ceiling with noise, square waves and worst-case tones |
| Reference | Plays in step with the song to the sample, and never reaches an export |
| Export | All nine formats are read back and measured at three sample rates; stems add up to the mix |
| Themes | Text in every built-in theme is readable against its background; theme files come back exactly and damaged ones are refused or corrected; applying a theme reaches everything on screen |
| Meters | VU needles read 0 at -18 dBFS and take 0.3 s to get there; level meters hold and release peaks; 32 channels of meters are timed |
| Load | 64 tracks without a dropout |
| Cores | Songs with plugins, buses and sends come out identical to the last bit whether or not work is shared; the worker pool does everything exactly once. Most other tests also run with work shared |
| Unsaved work | Survives a crash, for saved and never-saved sessions; damaged files are refused; earlier versions are kept, spaced out and limited |
| Installers | On GitHub, the Windows installer is run, the app opened, updated in place and removed; the Mac DMG is mounted, the app copied, its signature and version checked, and opened |
| Threads | 600 random operations against a live audio thread, also run under ThreadSanitizer and AddressSanitizer |

Set `SF_TEST_INSTALLED_PLUGINS=1` to also load, run and reopen every VST3 effect installed on the machine. This has passed on Linux with 21 effects from two makers (Dragonfly Reverb and ZamAudio). `SF_TEST_CATEGORY` set to `Engine`, `Recovery`, `Plugins`, `Editing`, `Instruments`, `Mixer`, `Mastering`, `Themes`, `Takes`, `Tempo`, `Stretch`, `Guitar`, `Amps` or `Performance` runs one group. With `SF_SOAK_MINUTES=30`, `Performance` also records two tracks for 30 simulated minutes over a playing song and compares every sample; that passed on Linux on 2026-12-29.

## What this can't show

Simulated devices don't prove that a particular interface or driver works. Before calling a platform supported, check by hand on real hardware and record the result in [COMPATIBILITY.md](COMPATIBILITY.md):

1. Record for 30 minutes at your normal buffer size. The dropout count in the status bar should stay at 0.
2. Connect an output to an input with a cable, record the playback of a click onto a second track, and zoom in. If the clicks don't line up, set the recording offset.
3. Unplug the interface while recording, then plug it back in.
4. Listen to input monitoring at 64 and 128 samples.
