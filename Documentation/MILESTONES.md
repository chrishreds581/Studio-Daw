# Milestones

A feature is listed as done only when it is implemented and tested.

| | Milestone | State |
|---|---|---|
| 1 | Audio engine, devices, basic recording | Implemented; automated tests pass on Windows and Linux; macOS run and hardware check outstanding |
| 2 | Multitrack arrangement and waveform editing | Main editing done and tested; see what is missing below |
| 3 | Mixer and routing | Console with basic channel strips; no sends or buses |
| 4 | VST3 hosting | Effects and instruments done and tested; automation still to come |
| 5 | MIDI engine, piano roll, controllers | Recording, playback, note editor and MIDI files done; control surfaces, CC editing and tools still to come |
| 6 | Virtual instruments | Synth, electric piano, drums and a one-sound sampler done; piano, multi-sampling and SoundFonts still to come |
| 7 | Guitar environment | Not started |
| 8 | Mastering | Not started |
| 9 | Graphics and themes | Not started, apart from the default theme |
| 10 | Optimisation, testing, installers | Build pipeline and installers exist early |

## Known limits of plugin hosting

- No parameter automation, sidechain inputs, MIDI to effects, separate outputs from multi-output instruments, or plugins on the master channel.
- No preset browser of our own. Use the one in the plugin's window.
- A plugin that crashes while being scanned can't harm the app. One that crashes while running still can: it runs in the same process. A plugin that crashes the app while loading is switched off at the next start.
- On an Apple Silicon Mac, plugins made only for Intel won't load.
- Bypassed plugins keep running, so that switching them is smooth. They still use CPU.

## Other known limits

- No time-stretching, pitch-shifting, transient detection or audio quantize.
- New takes cover older ones on the same track; the older take is still underneath. There are no take lanes or comping tools yet.
- One tempo and time signature for the whole song. Changing the tempo keeps MIDI on its bars and leaves audio where it is.
- No punch or loop recording. A loop is ignored while recording.
- MIDI being recorded isn't protected against a crash the way audio is.
- Pitch bend, the modulation wheel and the sustain pedal work live but aren't recorded yet.
- The built-in drums are synthesised, not samples of a real kit.
- The mix goes to the first two active outputs only.
- Overdub placement relies on the latency reported by the driver, plus the manual offset.

Folders from the project plan (`Mixer`, `Guitar`, `Mastering` and others) are created when their first working code arrives, so an empty folder never suggests a feature exists.
