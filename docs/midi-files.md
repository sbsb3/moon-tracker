# MIDI files

How standard MIDI files become songs, and songs MIDI files. SunVox can do both too. The choices here are our own: nobody has compared them with SunVox.

## Reading

"Open" and "Merge" take `.mid` files (`editor/midi_import` on top of `formats/midi_file`). The result is a new song, which has no file yet.

- **Time:** a quarter note is a beat, with four lines of six ticks. What lies between two lines gets a delay effect (40 to 5F), so times are exact to 1/64 of a line.
- **Modules:** each channel of each track gets one, in a row of the timeline of its own. Channel 10 gets a DrumSynth, and all others a Generator, because MIDI files hold no sounds.
- **Drums** play the fifth kit of the DrumSynth. It has 12 drums, so many of General MIDI share one; `editor/midi_drums.h` has the table.
- **Patterns** are four bars long, and longer where a note sounds over their end, because a pattern ends its notes. Parts without notes get none.
- **Tempo:** the first one is the song's, and later ones are effects 1F in patterns named "Tempo", on the nearest line. SunVox's tempo is in whole BPM, so others are rounded, which is reported.
- **Bars:** the first time signature sets the time grid.
- **Used:** velocity, volume (7), expression (11), panning (10), the sustain pedal (64), and the messages that end all notes. Volume 100 is the default volume of the module, and others follow a square curve. All tracks share the controllers of a channel. There is at most one change on a line.
- **Left out, and reported:** instruments and pitch bends. Other controllers, pressure and later time signatures are left out silently.
- **Files of format 2** hold separate songs, but their tracks play together here. Files that count frames instead of notes get 60 BPM, at which a quarter lasts a second.
- A note lasts until the line after the one where it began, or longer.

## Writing

"Export as MIDI" (`editor/midi_export`) plays the song's patterns without sound and writes down the notes that reach each module. So clones, jumps, changes of the tempo, delays and effects that choose notes are all in the file. A song that repeats for ever ends where it begins to repeat.

- **Time:** 768 ticks in a quarter, which are 24 of our ticks. Every delay is exact. One beat of SunVox, 24 ticks, is a quarter, whatever the ticks per line are.
- **Tracks:** one for each module that patterns play, after an empty one with the name of the song if it has one. The DrumSynth uses channel 10, with the keys of General MIDI. More than 15 other modules have to share channels, which is reported.
- **Notes** are written as they sound, with the module's relative note, rounded to semitones. Notes that modules such as MultiSynth make aren't in the file, only those that they get.
- **Volume and panning** of a module are written as controllers 7 and 10.
- **Left out, and reported:** slides, arpeggios, vibrato, changes of the velocity while a note sounds, and all other controllers.
- **Left out:** muted patterns and muted modules. Solo and mute that effects set for modules don't matter.

## Limits

A file may hold 2^22 events. At most 128 modules, 8192 patterns and 2^24 cells are made of one, and at most 128 notes on a line for each module. What doesn't fit is counted and reported.
