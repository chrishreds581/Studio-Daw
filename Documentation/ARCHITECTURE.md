# Architecture

```
 UI (Source/UI, Source/Themes)
   |  reads state, calls methods
 SessionController (Source/ProjectManager)      DeviceController (Source/AudioEngine)
   |  saved document <-> engine                   |  chooses, watches and recovers the device
 AudioEngine (Source/AudioEngine) <---------------+
   |-- PlaybackStream   disk -> audio
   |-- RecordingTake    audio -> disk (Source/AudioRecording)
```

The engine has no dependency on the UI, and the tests run it without one.

## Threads

| Thread | Does | Must not |
|---|---|---|
| Message | UI, session edits, transport requests | wait for the audio thread |
| Disk | reads clips, writes takes, frees retired objects | be needed for a callback to finish |
| Audio | mixes, captures, meters | allocate, lock, or touch files |
| Helpers (up to 7) | render tracks and buses for the audio thread | the same as the audio thread |

They communicate in four ways:

- **Parameters** (level, pan, mute and so on) are atomics. Level and pan ramp over 20 ms.
- **Transport requests** go through a lock-free queue.
- **Track lists** are immutable `RenderPlan`s swapped through one atomic pointer. The audio thread hands old plans to the disk thread for deletion.
- **Audio** moves through `ChunkFifo`, a wait-free queue of 1024-frame chunks filled and read in place.

One exception is outside our code: `juce::AudioDeviceManager` takes a normally uncontended lock around each callback, and sizes one buffer in the first callback after a device opens.

## Sharing work between cores

`RenderPlan::findStages` sorts tracks and buses into stages, where nothing in a stage depends on anything else in it. If a stage has at least two channels with plugins, and those took more than 0.15 ms recently, `WorkerPool` shares it between the audio thread and its helpers. Rendering a channel touches only that channel's own buffers. The audio thread then does all the mixing itself, always in the same order, so the result doesn't depend on who did what.

Helpers sleep on the operating system's semaphore. They ask for real-time priority and, on macOS, join the audio device's workgroup, which is what keeps them on fast cores on Apple Silicon.

## Autosave and backups

Changes are written to a hidden `.Name.autosave` file beside the session, which is deleted when the session is saved. Finding one that is newer than the session means the app closed unexpectedly. Saving first copies the version being replaced into a `Backups` folder.

## Seeking without locks

Every playback chunk carries its timeline position and a generation number. A seek increases the generation. The audio thread discards older chunks and starts once the disk thread reports that every track has buffered the new position. Playback therefore never starts with some tracks missing.

## Editing and undo

Edits are plain functions on plain data (`AudioEditing/ClipEditing`). Dragging a clip shows the result of running the edit on a copy of the document; letting go runs the same function for real. Undo keeps the previous documents. Undoing the removal of a plugin loads it again with the settings it had; plugins that weren't involved keep running untouched.

Clips on a track are layered: a later clip covers an earlier one, and a fade on the upper clip becomes a crossfade.

## Looping, click and count-in

Playback counts an ever-increasing stream position, and `Loop::map` turns that into a place on the timeline. The disk thread reads ahead through the loop point, so there is no seek and no gap. The count-in is simply a longer lead-in during which only the click is heard.

## Takes

Recording round a loop writes one continuous file. `AudioEditing/Comping` divides it into passes and stores them as `TakeData` on the track. What you hear is still ordinary clips: choosing a part rebuilds the clips and their short crossfades, so playback, editing and export know nothing about takes.

## Tempo changes

`AudioEngine/TempoMap.h` turns bars into seconds and back. The document's list of changes builds one, and it travels with the `RenderPlan`, so the click, the ruler and the MIDI file all use the same sums. A session is written in format 3 only if it has tempo changes, so older versions refuse it instead of playing it wrongly.

## Speed and pitch

`AudioEditing/Stretch` writes a new file in the background and the clip points to it, remembering the original so that changes never pile up. Signalsmith Stretch does the stretching. Pitch is changed by stretching and then resampling, which keeps notes exactly in tune.

## MIDI and instruments

An instrument track's notes become a sorted, immutable list of events that travels with the `RenderPlan`. The audio thread finds each block's events by binary search and places them on their exact sample. It tracks which notes are sounding, and releases them on stop, on a jump and at the loop point.

Live notes from keyboards arrive through a queue that the audio thread reads without locking. When recording, each is stamped with what the player was hearing at that moment.

The built-in instruments are presented to the host exactly like installed plugins, so windows, saving, undo, export and delay compensation need nothing special.

## Mixer

`Mixer/MixGraph` works out the signal flow from the document with plain functions: the order to process channels in, how long each path must wait, and which paths solo leaves open. Connections that would make a loop are refused, and dropped if found in a file. `LiveMix` turns the result into the engine's `RenderPlan`. Each connection keeps its smoothed level in an `EdgeRuntime` that outlives plans, so changing the routing doesn't click.

Solo works on connections, not channels: a path is open if it carries something soloed onward or leads to it. Soloing a track keeps its buses and effect returns; soloing a bus keeps what feeds it.

A **sidechain** is one more connection in the graph, ending at a plugin's second input instead of a channel. It gets the same latency alignment as the rest, and stays open when solo or mute closes the others.

**Automation** curves travel with the plan. Level, pan and VCA curves are followed in 32-sample pieces, and plugin settings once per block of up to 1024 samples. Each is read at the moment its audio will be heard, allowing for the latency still ahead of it. While a control is held, an atomic flag lets the hand override the curve. Moves are thinned and written into the document on release.

**Effects** share `Mixer/EffectBase.h`. Equalisers use filters whose response is fitted to the analogue one, so they need no oversampling and add no latency. Stages that distort run at four or eight times the sample rate. The guitar amp and pedals (`Source/Guitar`) work the same way: the preamp stages run oversampled, and the tone stack is solved from its component values. The tuner takes its input straight from the audio callback through a lock-free queue and does its analysis on the message thread.

**Captured amps** (`Guitar/NamModel`) wrap NeuralAmpModelerCore, converting the sample rate each way when needed. A new amp is prepared on the message thread and handed over through an atomic pointer; the audio thread fades out, swaps and fades in, and hands the old one back to be deleted.

**581 Amps** (`Source/Amps`) is a second program built from the same effects. `RigProcessor` keeps the chain as a list of the same `PluginSlot`s the studio uses, and swaps whole chains the same way as captured amps.

**Mastering.** The audio thread copies the signal before and after the master's plugins into two lock-free queues; `MasterMonitor` does all measuring on the message thread. A reference song is held in memory as part of the `RenderPlan` and replaces the mix after the meters, so it can't affect a measurement or an export.

**Export** runs a second `AudioEngine` with no device, driven block by block, so an export can't differ from playback in routing, automation or timing. Every chosen format is written in the same pass. Stems are further passes with other connections closed, each after a silence long enough for reverbs to empty.

## Themes

`sf::colours` holds the colours in use and `sf::look` the materials. Components read them while painting, so applying a theme is one repaint. Colours that JUCE stores inside a component are registered with `look::follow`, which sets them again when the theme changes. Textures are generated once per theme at twice their drawn size, and a VU meter's card once per size. Meters run at 60 frames a second and repaint only when something visible moved.

The audio thread only stores a peak and a running average per channel. It knows nothing about drawing.

## Plugins

`PluginHost` finds and loads VST3 files. Each file is inspected by a second copy of the app that exits afterwards, so a plugin that crashes or hangs is listed as failed and nothing else is affected.

`PluginSlot` presents every effect as stereo in, stereo out. It removes infinite or NaN output, and its bypass fades to the input delayed by the plugin's latency. Plugins are created and destroyed on the message thread only: ones that are removed wait there until the engine has let go of them.

**Delay compensation.** A track with *L* samples of latency between its clips and the output, in its own plugins and in the buses after it, reads its clips *L* samples early, so everything lines up at the output. Only where one channel reaches the output by two paths of different length is the shorter one held back. Live monitoring on one track isn't slowed by plugins on another. Playback begins with a silent lead-in as long as the largest *L*, so the first note isn't cut off.

Recording is taken before the plugins. An export uses its own copies of the plugins, so playback isn't disturbed.

## Recording

- The file position of every sample follows the transport. If the disk stalls for longer than the four-second queue, the gap is written as silence and reported, so later audio stays in time.
- A clip starts `input latency + output latency + user offset` samples into its file, which lines it up with what the player heard. After Stop, recording continues for that long so the end isn't cut off.
- The WAV header is refreshed every second. A small journal beside the session names the takes in progress. After a crash, opening the session restores them, losing at most about the last second.

## Sample rates

A session takes the device's rate at its first recording. If the device later runs at another rate, 581 asks it to switch, and otherwise refuses to play and says why. It never resamples silently. Imported files at another rate are converted once, on import, with errors more than 100 dB down.

## Session format

A session is a folder: `Name/Name.sforge` (JSON, versioned) and `Name/Audio/`. Saves replace the file atomically. Removing a clip or track never deletes audio.
