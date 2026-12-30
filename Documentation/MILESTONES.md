# Milestones

A feature is listed as done only when it is implemented and tested.

| | Milestone | State |
|---|---|---|
| 1 | Audio engine, devices, basic recording | Implemented; automated tests pass on Windows and Linux; macOS run and hardware check outstanding |
| 2 | Multitrack arrangement and waveform editing | Editing, takes and comping, speed and pitch, and tempo changes done and tested; see what is missing below |
| 3 | Mixer and routing | Buses, sends, routing, sidechains, VCAs, automation and channel effects done and tested; see what is missing below |
| 4 | VST3 hosting | Effects, instruments and automation done and tested |
| 5 | MIDI engine, piano roll, controllers | Recording, playback, note editor and MIDI files done; control surfaces, CC editing and tools still to come |
| 6 | Virtual instruments | Synth, electric piano, drums and a one-sound sampler done; piano, multi-sampling and SoundFonts still to come |
| 7 | Guitar environment | Guitar amp, pedals, cabinet loading, tuner, bass rig, and studio EQs and compressors done and tested; a drawn pedalboard and one-step reamping are still to come |
| 8 | Mastering | Done and tested; see what is missing below |
| 9 | Graphics and themes | Done and tested; see what is missing below |
| 10 | Optimisation, testing, installers | Work shared between processor cores, autosave and backups, long stress runs, and installers that are installed, opened and removed by the automatic checks. Hands-on checks with real interfaces are still needed |

## Known limits of plugin hosting

- No MIDI to effects, or separate outputs from multi-output instruments.
- No preset browser of our own. Use the one in the plugin's window.
- A plugin that crashes while being scanned can't harm the app. One that crashes while running still can: it runs in the same process. A plugin that crashes the app while loading is switched off at the next start.
- On an Apple Silicon Mac, plugins made only for Intel won't load.
- Bypassed plugins keep running, so that switching them is smooth. They still use CPU.

- Moves made in a plugin's own window aren't recorded as automation. Draw them instead; the setting you last moved is at the top of the plugin's list.

## Known limits of performance and stability

- Work is shared between cores one track or bus at a time. One channel with a very heavy chain of plugins still has to fit on a single core, and so does the master.
- Up to 8 cores are used.
- A plugin that crashes while playing takes 581 with it. Autosave limits the loss to about a minute of changes when stopped, or five while playing.
- The builds aren't signed with a paid Apple or Microsoft certificate, so both systems warn on first launch.

## Known limits of graphics and themes

- Panels, wood, knobs and faders are drawn by the program, not photographed. They stay sharp on Retina and 4K screens.
- Interface sizes that wouldn't fit your main screen are greyed out.
- VST3 plugins keep their own look. The spectrum and curve displays in 581's own effects stay dark in every theme.
- Themes have been looked at on Linux. How they look on macOS and Windows, on real Retina and 4K screens, still needs checking.

## Known limits of the mixer

- A sidechain takes its signal before the other channel's fader, and keeps working when that channel is muted. Changing it reloads the plugin, which can be heard as a short gap.
- No track folders or outputs beyond the first stereo pair.
- Fader moves aren't recorded as automation during an audio or MIDI recording.
- One send from a channel to each bus.
- A VCA's own curve applies to its tracks, but VCAs can't control other VCAs, and soloing isn't available on them.
- 581 Limiter holds sample peaks under its ceiling. It doesn't measure peaks between samples (true peak), so leave a decibel of room for streaming services.
- 581 Bass Rig's cabinets are shaped with filters, not recorded from real speakers, and it doesn't load impulse responses itself. Switch the cabinet off and add 581 Cabinet after it.
- The FET, Opto, Bus, Tube EQ and Bass Rig effects run their processing at a higher rate and add a little over a millisecond of latency, which is compensated in the mix but heard when monitoring live.
- 581 EQ bands above about 10 kHz are narrower at 44.1 and 48 kHz than at higher rates, as with most simple digital equalisers. 581 Pro EQ and 581 Tube EQ don't have this problem.
- The curve on an audio track stays where it is in time when the tempo changes; on an instrument track it moves with the bars.

## Known limits of the guitar gear

- The amps, pedals and cabinets are 581's own designs, not copies of particular products. The tone stack was checked against a full circuit calculation; the rest was tuned by measurement and still needs guitarists' ears.
- The built-in cabinets are shaped with filters, not recorded from real speakers. Use 581 Cabinet with an impulse response for a recorded one.
- 581 Cabinet uses the first half second of an impulse response, and refuses files that look like recordings.
- 581 Dual Amp plays `.nam` files with one input and one output, using the Neural Amp Modeler project's own engine. 581 can't make captures.
- Two full-size captures are heavy: on the test machine each took about 14% of one processor core. `build-on-mac.sh` roughly halves that on Intel Macs from 2013 on. Lighter captures (Lite, Feather, Nano) help on older computers.
- Captures are made at one sample rate, nearly always 48 kHz. At other rates 581 converts there and back, which adds 1.4 ms of latency.

## Known limits of 581 Amps

- Up to 12 blocks in one line. No splitting into two separate chains of effects, except inside the Dual Amp.
- In a DAW, the blocks' on switches, input, output and tempo can be automated. Knobs inside the blocks can't be yet.
- No MIDI or footswitch control yet.
- It starts from 581's effects as they are when added. Changing one there doesn't change your songs in 581.

## Known limits of mastering and export

- Files are exported at the session's sample rate, except that MP3 stops at 48 kHz. There is no choice of another rate yet.
- The measurements restart each time playback starts, so play the song from start to finish to judge its loudness. The export reports the exact figures.
- The master fader comes after the plugins. Turning it up can take the song past the maximizer's ceiling.
- 581 Maximizer's ceiling was tested to within 0.05 dB with this app's own true-peak meter, which itself reads within the EBU's tolerance. MP3 and AAC encoding can add a few tenths, so leave at least 1 dB for streaming.
- LAME turns MP3s below 320 kbps down by about a quarter of a decibel to avoid clipping.
- Stems add up to the mix exactly while the master's plugins are off, except where a compressor or distortion on a shared bus reacts to several tracks together.
- No album layout, track gaps or metadata beyond an MP3's title.

## Other known limits

- No transient detection, audio quantize or punch recording.
- Tempo changes are steps. There are no gradual ramps.
- Recordings follow a tempo change only if you ask them to, and only if 581 knows their tempo. It knows it for recordings made in 581; for imported files, set it from the clip's menu.
- Large changes of speed soften drum hits. Small ones, up to about 10%, are hard to hear on most material.
- Changing a clip's speed or pitch writes a new file beside the session and keeps the original.
- Changing the speed of a comped part cuts its link with the takes, so choosing another take replaces it.
- MIDI being recorded isn't protected against a crash the way audio is.
- Pitch bend, the modulation wheel and the sustain pedal work live but aren't recorded yet.
- The built-in drums are synthesised, not samples of a real kit.
- Overdub placement relies on the latency reported by the driver, plus the manual offset.

Folders from the project plan (`Guitar`, `Mastering` and others) are created when their first working code arrives, so an empty folder never suggests a feature exists.
