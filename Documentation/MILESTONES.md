# Milestones

A feature is listed as done only when it is implemented and tested.

| | Milestone | State |
|---|---|---|
| 1 | Audio engine, devices, basic recording | Implemented; automated tests pass on Windows and Linux; macOS run and hardware check outstanding |
| 2 | Multitrack arrangement and waveform editing | Main editing done and tested; see what is missing below |
| 3 | Mixer and routing | Buses, sends, routing, VCAs, automation and channel effects done and tested; see what is missing below |
| 4 | VST3 hosting | Effects, instruments and automation done and tested |
| 5 | MIDI engine, piano roll, controllers | Recording, playback, note editor and MIDI files done; control surfaces, CC editing and tools still to come |
| 6 | Virtual instruments | Synth, electric piano, drums and a one-sound sampler done; piano, multi-sampling and SoundFonts still to come |
| 7 | Guitar environment | Tuner, bass rig, and studio EQs and compressors done and tested; guitar amps, cabinets, pedalboard and one-step reamping were set aside for now |
| 8 | Mastering | Done and tested; see what is missing below |
| 9 | Graphics and themes | Done and tested; see what is missing below |
| 10 | Optimisation, testing, installers | Work shared between processor cores, autosave and backups, long stress runs, and installers that are installed, opened and removed by the automatic checks. Hands-on checks with real interfaces are still needed |

## Known limits of plugin hosting

- No sidechain inputs, MIDI to effects, or separate outputs from multi-output instruments.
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

- No sidechain routing, track folders or outputs beyond the first stereo pair.
- Fader moves aren't recorded as automation during an audio or MIDI recording.
- One send from a channel to each bus.
- A VCA's own curve applies to its tracks, but VCAs can't control other VCAs, and soloing isn't available on them.
- 581 Limiter holds sample peaks under its ceiling. It doesn't measure peaks between samples (true peak), so leave a decibel of room for streaming services.
- 581 Bass Rig's cabinets are shaped with filters, not recorded from real speakers, and it can't load impulse responses yet. Switch the cabinet off to use an impulse response plugin after it.
- The FET, Opto, Bus, Tube EQ and Bass Rig effects run their processing at a higher rate and add a little over a millisecond of latency, which is compensated in the mix but heard when monitoring live.
- 581 EQ bands above about 10 kHz are narrower at 44.1 and 48 kHz than at higher rates, as with most simple digital equalisers. 581 Pro EQ and 581 Tube EQ don't have this problem.
- The curve on an audio track stays where it is in time when the tempo changes; on an instrument track it moves with the bars.

## Known limits of mastering and export

- Files are exported at the session's sample rate, except that MP3 stops at 48 kHz. There is no choice of another rate yet.
- The measurements restart each time playback starts, so play the song from start to finish to judge its loudness. The export reports the exact figures.
- The master fader comes after the plugins. Turning it up can take the song past the maximizer's ceiling.
- 581 Maximizer's ceiling was tested to within 0.05 dB with this app's own true-peak meter, which itself reads within the EBU's tolerance. MP3 and AAC encoding can add a few tenths, so leave at least 1 dB for streaming.
- LAME turns MP3s below 320 kbps down by about a quarter of a decibel to avoid clipping.
- Stems add up to the mix exactly while the master's plugins are off, except where a compressor or distortion on a shared bus reacts to several tracks together.
- No album layout, track gaps or metadata beyond an MP3's title.

## Other known limits

- No time-stretching, pitch-shifting, transient detection or audio quantize.
- New takes cover older ones on the same track; the older take is still underneath. There are no take lanes or comping tools yet.
- One tempo and time signature for the whole song. Changing the tempo keeps MIDI on its bars and leaves audio where it is.
- No punch or loop recording. A loop is ignored while recording.
- MIDI being recorded isn't protected against a crash the way audio is.
- Pitch bend, the modulation wheel and the sustain pedal work live but aren't recorded yet.
- The built-in drums are synthesised, not samples of a real kit.
- Overdub placement relies on the latency reported by the driver, plus the manual offset.

Folders from the project plan (`Guitar`, `Mastering` and others) are created when their first working code arrives, so an empty folder never suggests a feature exists.
