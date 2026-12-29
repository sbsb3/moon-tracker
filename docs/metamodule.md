# MetaModule

A module that contains a whole song. SunVox 1.3b had none, so it is written from the description in the SunVox manual. The controllers' numbers, ranges and defaults and the layout of the data come from the file format that [Radiant Voices](https://github.com/metrasynth/radiant-voices) documents, and were checked against songs made with SunVox 1.9 to 2.1. How it plays was then [compared with SunVox](#compared-with-sunvox) 2.1.4d. [Guesses](#guesses) lists what is still open.

`src/editor/make_metamodule.cpp` turns modules of a song into one. The code of the module is in `src/engine/metamodule.cpp`, because the module contains an engine. `src/engine/module_factory.h` creates it like any other module.

## How it plays

- The song inside has an engine of its own, which renders between the events that the module gets. Its volume, BPM and ticks per line are the module's controllers: volume 256 leaves the level as it is.
- **Input module:** gets the sound and the notes that arrive at the MetaModule. Tunings inside and outside add up.
- **Play patterns:** every note starts the song from its beginning, also while others are held. "Repeat" and "once" stop it with the last note, and the endless modes don't. Changing to "repeat" or "once" stops it too if no note is held.
- **Effects 07 and 09** move the song to a line, at once: 09 to line `XXYY`, and 07 to a share of the song, where 0x8000 is its beginning again. They start a song that has ended too. Beyond the end, 09 goes to the restart line if the song repeats, and otherwise ends it. If the cell has a module number, no note is needed. While "Play patterns" is off, they do nothing here.
- **Tempo:** effects inside can change the song's tempo, which then stays, also when the song starts again. The controllers for BPM and ticks per line set one of the two again. A new BPM counts for the rest of the tick as well.
- **Controllers of users:** up to 96, each of which changes a controller of a module inside, with the same range. Their numbers in patterns start at 6. They can lead to a controller that a user has defined in a MetaModule inside.
- Up to 8 songs can be inside each other, with the outer one. Deeper ones are silent, and reported.
- An edit of the song inside, its options or its list of controllers replaces the module, which ends its notes. Changing the controllers' values doesn't.
- For solo and bypass, a MetaModule without inputs counts as a synth, and one with inputs as an effect.

## Making one from modules

"Make a MetaModule" moves the selected modules into a new song. The MetaModule takes over the slot of the module that gets notes or sound from outside, their links, and their place in the patterns. The song then sounds the same.

- **Controllers:** each one that patterns change becomes a controller of a user, and the patterns get its number. In a cell without a module number, that is the module that the last note above it on the track went to.
- **MIDI:** controllers that a MIDI device changes become controllers of a user as well, and the assignments move to the MetaModule. It plays the MIDI notes that the module at its entrance did. Modules inside hear none by themselves, whatever they are set to.
- **Tempo:** the song inside starts with the tempo of the outer one and follows it.
- **Not possible** if the sound would change for sure. The interface then says why:
  - More than one of the modules gets notes or sound from outside, or they lead to different modules outside.
  - The way from one of them to another goes through a module that isn't selected.
  - A module outside that changes controllers by their number, such as MultiCtl, leads inside. It has to be selected too.
  - A [link to a controller](event-modules.md#links-to-controllers) crosses the edge.
  - A module at the edge treats each of its links differently: Modulator and Compressor their inputs, MultiCtl and MultiSynth their outputs.
  - Solo is on, patterns change an option, patterns and MIDI change more than 96 controllers, or too many songs would be inside each other.
- **Possible, but with a warning:**
  - Controllers that a pattern changes for a single note, such as panning, then change all notes.
  - Effects 13 to 15 and "stop the module" concern the whole MetaModule.
  - With supertracks, a pattern can begin with a controller of a module that another pattern played. Such cells stay as they are.
- After a jump in a pattern, another module may have played last than the one above. This isn't noticed.
- Random numbers inside come from another seed, so noise differs in detail.

## Editing the song inside

"Open the song inside" shows it in all panels, and "Back" leads to the song around it. `editor/song_stack` keeps the songs that are open.

- **One history:** every change is written into the outermost song at once, so undo works across all songs, and saving, exporting and autosaving always take the whole song. Undoing a change of a song that isn't shown says so. If the module that the song is in goes away, the song around it is shown.
- **Settings:** the song appears with the values that the MetaModule's controllers give it: volume, tempo, and the controllers of users. Changing one of these inside changes the controller outside too.
- **Sound:** only the song inside plays meanwhile, by itself, so an effect gets no input from outside. The song stops when another one is shown.
- **Format:** the first change turns a song in SunVox's format into ours. Looking at it changes nothing.
- **Large songs:** each change writes the song inside again. In a release build on one computer, that took about 2 ms, and 9 ms more for each megabyte of samples. Each step for undo keeps the song before and after it, so the history of a song with many samples is short.

## Options

| In patterns | Option | |
| --- | --- | --- |
| 7F | Arpeggiator | A note moves the pitch of the song's patterns, with C5 as their own pitch. So do its slides |
| 7E | Apply velocity | The velocity of a note scales the velocities that the patterns send after it. Notes that sound keep theirs, and those for the input module aren't scaled again |
| 7D | Event output | What is sent to the output inside goes to the modules that the MetaModule is linked to. On by default. Files store 1 for off, but in patterns 1 is on |
| 7A | Follow the tempo outside | Takes BPM and ticks per line when the option is turned on and whenever one of them changes outside. In between, the song inside can change its own |
| 79 | Ignore jumps after the last note | Only in the endless modes |
| 78 | Jump to pattern RL after the last note | Only in the endless modes. The jump comes at once, in the middle of a line |

Turning 7F or 7E on or off has no effect before the next note, slide or change of velocity.

## Data

| Block | Contents |
| --- | --- |
| 0 | The song, as a file in SunVox's format or [ours](project-format.md). Imported songs keep the file that they had |
| 1 | For each controller of a user, the slot of a module and the number of its controller, counted from 0. 16 bits each |
| 2 | Options. The first byte is the number of controllers of users |
| 8 and up | Names of these controllers. "@" and a hexadecimal digit at the start is the color of a group in SunVox; we keep it, but don't show it |

A controller's value outside replaces the one that the song inside has. SunVox does the opposite when it loads a song, but it writes both alike: in its example songs, all 3684 such values agree.

## Not supported

- 7B and 7C, which choose the module that a keyboard plays.
- The colors of groups.

## Compared with SunVox

About 200 small songs were played by the library of SunVox 2.1.4d and by our engine, and the notes compared line by line, or their beginnings to the frame. This covered the modes, the options, the tempo, the input module, controllers of users, the event output, effects 07 and 09, and muted patterns and the restart line inside, which count as in any other song.

- **Tracks:** a note from outside and one of a pattern inside replace each other if both play the same module, on the same track of a pattern with the same number. Ours does so too, but not for notes that come through another module, nor through two MetaModules, which wasn't measured.
- **After the end of the song inside,** notes from outside go on.
- "All notes off" stops the song in every mode.

Where ours differs on purpose:

- When the event output is turned off, or another input module is chosen, notes that sound still end with their note off. In SunVox they hang.
- Notes with a delay of less than a tick are exact to a frame, unless the song's delays last whole ticks, as in imported ones. SunVox gives them to a MetaModule at the beginning of the tick.
- After a change of the tempo from outside, the next tick inside comes at its exact time. In SunVox it can be late by up to a block of the sound card.
- Patterns can't set BPM and ticks per line beyond their range. SunVox takes such values as they are.

## Guesses

- Values of effect 07 above 0x8000 count as 0x8000. SunVox goes around the song again with them.
- If "Play patterns" is turned off while a pattern inside and a note from outside share a module, SunVox can end the note from outside, and ours goes on. The case is known from one song and isn't understood.
- The input module gets effects 07 and 09 as well, whatever "Play patterns" is.
- With "all notes off", every module inside releases its notes while the song's patterns are off, and otherwise only those that play notes from outside.
- Starting again releases the notes of the song, but doesn't cut its echoes. For notes, this was measured.
- A user's controller changes the whole module inside, never a single note.
- What plays in SunVox while the song inside is shown is unknown. In ours, it plays alone.
- What SunVox does to patterns and controllers when it makes a MetaModule is unknown. Ours keeps the sound.
