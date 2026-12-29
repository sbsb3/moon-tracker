# MIDI output

A module can play a MIDI device: a synthesizer, another program, or anything else with a MIDI port. The code is `src/engine/module_midi.cpp`, which turns events into messages on the audio thread, `midi_sender.cpp`, which gives them a time, and `src/io/midi_output.cpp`, which sends them.

## Settings

The properties of a module choose a port, a channel, a program and a bank. They belong to the song. If the port isn't there, nothing is sent, and it is used as soon as it appears.

- The module itself plays as before. For the device alone, leave it unconnected or turn its volume down. A module with a port runs even if nothing links it to the output.
- Any module works. An event module such as a MultiSynth sends the notes that it gets, not those that it passes on: give the port to the module that it plays.
- Several modules can share a port and a channel.
- Ports are known by their names, without the number that Windows and Linux add. Of several with the same name, the first is used.

## Messages

| Event | Message |
| --- | --- |
| Note | Note on. The key is that of the pattern, counted from 0, so C5 is middle C, 60. The module's own tuning doesn't count. Velocities 1 to 256 become 1 to 127; 0 sends nothing |
| End of a note, stop | Note off |
| Controllers 80 to FF | Controllers 0 to 127 of the device |

- **Values** go from 0 to 0x8000. The device's controllers 0 to 31 have 14 bits: the upper 7 go to the controller, and then the lower 7 to the one that is higher by 32. The others get the upper 7. Option 8 of effect 34 leaves out the lower half.
- **Effect 35** (`XXYY`) sends another message in place of controller `YY` of the module: program change (`XX` 0), channel pressure (1) or pitch bend (2). `YY` 00 ends that. It lasts until the song starts again, and edits keep it.
- **Program and bank** are sent before the first note or controller after a start, and after they were changed. The bank is sent as controllers 0 and 32.
- **Event modules**, such as Pitch2Ctl, reach the device's controllers with the same numbers.
- **Muted** modules begin no notes and change no controllers, also when another module is solo.
- The same key again ends the first note, because a device can't tell the two apart. At most 256 notes sound; then the oldest one ends.

Slides, vibrato and changes of velocity while a note sounds aren't sent, since MIDI has no message for a single note's pitch. Use a controller with effect 35.

## Timing

Each message has the time of its frame. Sound cards ask for blocks in bursts, so that time is evened out over several blocks, and a thread sends each message when it is due. It waits as long as the card has sound buffered, so that both are heard together. The delay of the device isn't known. That thread wakes up every millisecond.

If a port closes or the program ends, the keys that are still down are let go.

In a test on Windows, 64 lines of 120 ms each went through a virtual port while `tracker_play` played. All 128 messages arrived in order. The steps between lines were 119.5 ms on average, between 106 and 123, with a standard deviation of 2.5 ms.

## Not supported

- Songs inside MetaModules. The import report says so. While such a song is open for editing, it plays alone, and its devices work.
- Clock, start and stop, System Exclusive, and key pressure.

## Files

SunVox stores the port in the chunk `SMIN`, the channel in `SMIC`, the bank in `SMIB` and the program in `SMIP`, with −1 for none. The meaning comes from Radiant Voices, an open-source library for SunVox files. No code was taken. In 39,000 modules of the songs shipped with SunVox 2.1.4d, three have a port, and all have channel 0 and no bank or program. Port names in SunVox can differ from ours, and then the port has to be chosen again. [project-format.md](project-format.md) has our own members.

## Guesses

The SunVox library sends no MIDI, so nothing here was compared. The manual describes the controllers and effect 35. Ours are:

- `SMIC` 0, which Radiant Voices calls "all channels", means the first channel.
- Notes keep their key whatever the module's tuning.
- What mute does, when program and bank are sent, and how long effect 35 lasts.
- The values of the messages of effect 35 are scaled like those of controllers, so 0x4000 is the centre of the pitch bend.
- Several messages can take the place of the same controller, and then all of them are sent.
