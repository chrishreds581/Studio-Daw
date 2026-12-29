# Milestones

A feature is listed as done only when it is implemented and tested.

| | Milestone | State |
|---|---|---|
| 1 | Audio engine, devices, basic recording | Implemented; automated tests pass on Windows and Linux; macOS run and hardware check outstanding |
| 2 | Multitrack arrangement and waveform editing | Next |
| 3 | Mixer and routing | Console with basic channel strips; no inserts, sends or buses |
| 4 | VST3 hosting | Effects done ahead of schedule and tested; instruments and automation still to come |
| 5 | MIDI engine, piano roll, controllers | Not started |
| 6 | Virtual instruments | Not started |
| 7 | Guitar environment | Not started |
| 8 | Mastering | Not started |
| 9 | Graphics and themes | Not started, apart from the default theme |
| 10 | Optimisation, testing, installers | Build pipeline and installers exist early |

## Known limits of plugin hosting

- Effects only. Instruments are found but can't be used until there is MIDI.
- No parameter automation, sidechain inputs, MIDI to effects, or plugins on the master channel.
- No preset browser of our own. Use the one in the plugin's window.
- A plugin that crashes while being scanned can't harm the app. One that crashes while running still can: it runs in the same process. A plugin that crashes the app while loading is switched off at the next start.
- On an Apple Silicon Mac, plugins made only for Intel won't load.
- Bypassed plugins keep running, so that switching them is smooth. They still use CPU.

## Known limits in Milestone 1

- Clips can be selected and removed, but not moved, split, trimmed or faded. There is no undo.
- New takes on a track sit on top of older ones and both play. Remove the one you don't want. Take lanes come in Milestone 2.
- Audio can't be imported.
- There is no metronome, tempo or bar grid, and no loop or punch recording.
- The mix goes to the first two active outputs only.
- Overdub placement relies on the latency reported by the driver, plus the manual offset.

Folders from the project plan (`PluginHost`, `MIDI`, `Mastering` and others) are created when their first working code arrives, so an empty folder never suggests a feature exists.
