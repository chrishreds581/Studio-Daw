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

They communicate in four ways:

- **Parameters** (level, pan, mute and so on) are atomics. Level and pan ramp over 20 ms.
- **Transport requests** go through a lock-free queue.
- **Track lists** are immutable `RenderPlan`s swapped through one atomic pointer. The audio thread hands old plans to the disk thread for deletion.
- **Audio** moves through `ChunkFifo`, a wait-free queue of 1024-frame chunks filled and read in place.

One exception is outside our code: `juce::AudioDeviceManager` takes a normally uncontended lock around each callback, and sizes one buffer in the first callback after a device opens. Replacing it is under consideration for Milestone 10.

## Seeking without locks

Every playback chunk carries its timeline position and a generation number. A seek increases the generation. The audio thread discards older chunks and starts once the disk thread reports that every track has buffered the new position. Playback therefore never starts with some tracks missing.

## Plugins

`PluginHost` finds and loads VST3 files. Each file is inspected by a second copy of the app that exits afterwards, so a plugin that crashes or hangs is listed as failed and nothing else is affected.

`PluginSlot` presents every effect as stereo in, stereo out. It removes infinite or NaN output, and its bypass fades to the input delayed by the plugin's latency. Plugins are created and destroyed on the message thread only: ones that are removed wait there until the engine has let go of them.

**Delay compensation.** A track whose plugins add *L* samples of latency reads its clips *L* samples early, so its output lines up with every other track. Nothing is delayed to wait for anything else, so live monitoring on one track isn't slowed by plugins on another. Playback begins with a silent lead-in as long as the largest *L*, so the first note isn't cut off.

Recording is taken before the plugins. An export uses its own copies of the plugins, so playback isn't disturbed.

## Recording

- The file position of every sample follows the transport. If the disk stalls for longer than the four-second queue, the gap is written as silence and reported, so later audio stays in time.
- A clip starts `input latency + output latency + user offset` samples into its file, which lines it up with what the player heard. After Stop, recording continues for that long so the end isn't cut off.
- The WAV header is refreshed every second. A small journal beside the session names the takes in progress. After a crash, opening the session restores them, losing at most about the last second.

## Sample rates

A session takes the device's rate at its first recording. If the device later runs at another rate, 581 asks it to switch, and otherwise refuses to play and says why. It never resamples silently. High-quality conversion comes with audio import in Milestone 2.

## Session format

A session is a folder: `Name/Name.sforge` (JSON, versioned) and `Name/Audio/`. Saves replace the file atomically. Removing a clip or track never deletes audio.
