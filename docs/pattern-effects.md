# Pattern effects

What the engine does with the effect column of a pattern, and with [commands in the note column](#note-commands). `XXYY` is the parameter, in hexadecimal; `XX` and `YY` are its two bytes. An effect belongs to the last note of its track. If the cell has a module number, effects 07, 09 and 13 to 15 go to that module.

Effects 01 to 03, 08 to 0A and 0F are ported from SunVox 1.3b, and the others are written from the description in the SunVox manual. Those that change notes and their order were then compared with SunVox 2.1.4d, tick by tick; see [How they compare](#how-they-compare). Where 1.3b does something else, ours follows 2.1.4d, which plays old songs that way too. [Guesses](#guesses) lists what is still open.

## Notes

| Effect | Name | Parameter |
| --- | --- | --- |
| 01, 02 | Slide up, down | Speed per tick; 0x40 is a semitone. 0 repeats the last speed, or 0x100 if there was none |
| 03 | Slide to the cell's note | As above. With "set pitch", the slide takes one line instead |
| 04 | Vibrato, down first | `XX`: frequency, 0x20 is one period per line. `YY`: depth, 0x40 is a semitone. 0 repeats the last parameter |
| 05, 06 | Bend up, down. Replaces the last bend, but not what slides have added | 0x100 is a semitone |
| 07 | Sample offset, relative | 0 to 0x8000 is the whole sample. In an Analog Generator, a Generator or an FMX, a whole cycle: the waveform goes on from there. In a [MetaModule](metamodule.md), the whole song inside |
| 08 | Arpeggio | Semitones of the second and third note |
| 09 | Sample offset | In 256 frames. Where 07 sets a phase, 0x80 is a whole cycle. In a MetaModule, the line to go to |
| 0A | Velocity slide | Per tick: `XX` up, or `YY` down |
| 11, 12 | Slide up, down once, at the start of the line | As 01 and 02, with the same memory |
| 19 | Start the note again | Every `XXYY` ticks of the line |
| 1A | Velocity slide, once | `XX` up and `YY` down, both at once |
| 1C | Cut after `YY` ticks | `XX` = 00: note off. `XX` = 10: velocity 0 |
| 1D | Delay the cell | In ticks. A cell that is due after the end of its line isn't played |
| 40 to 5F | Delay the cell | In 1/32 of the line, exact to a frame or rounded down to a tick; see below. `XXYY` still belongs to the controller |

## Notes and values by chance or from other cells

| Effect | Name | Parameter |
| --- | --- | --- |
| 20 | Play the cell with a probability | 0 to 0x8000 |
| 21 | The same, with a random velocity. Without a note, it changes that of the one that sounds | 0 to 0x8000 |
| 22 | Random value for the cell's controller | The largest value |
| 23 | Random value for the cell's controller | From `XX` to `YY`, where FF is the controller's maximum |
| 24, 25 | Note from line `XXYY`, or from a random line from `XX` to `YY` | Same track |
| 26, 27 | Note from track `XXYY`, or from a random track from `XX` to `YY` | Same line |
| 28, 29 | As 24 and 25 | Track 0 |

With 24 to 29, a note in the cell transposes the other note: C5 leaves it as it is. A module in the cell replaces the other cell's. The velocity is always that of the cell itself, or full.

Random numbers come from the engine's seed, so an export gives the same result every time.

## Song and modules

| Effect | Name | Parameter |
| --- | --- | --- |
| 0F | Tempo | Below 0x20: ticks per line. Otherwise BPM. F001 to F020 and F100 to F120 set the grid of SunVox's editor and are ignored |
| 13, 14 | Set, reset flags of the module | 0x001 mute, 0x010 solo, 0x100 bypass |
| 15 | Tune the module, for the notes that follow | `XX`: relative note, 80 is none. `YY`: finetune, 80 is none and FF a semitone. 00 leaves either as it is |
| 1F | BPM | |
| 30 | Stop the song | |
| 31 | Jump after this line | Line, see 32 |
| 32 | What the line of a jump is relative to | 0: start of the song. 1, 2: start of the pattern, forwards or backwards. 3, 4: next line, forwards or backwards |
| 34 | Set (`XX`) or reset (`YY`) options | 1: no pitch slide on the first tick of a line. 2: the same for velocity slides. 8: MIDI controllers without their lower halves. Others are ignored |
| 35 | Send another MIDI message in place of a controller of the module | `XX`: 0 program change, 1 channel pressure, 2 pitch bend. `YY`: the controller, from 80, or 00 for none. See [midi-output.md](midi-output.md) |

Flags and tuning stay until the song is edited there or loaded again, as with controllers. The jump mode and options last until playback starts again. Saving a song never saves what an effect changed.

A song that jumps back can repeat for ever. Its length, and an export, then end where it starts to repeat. The length follows the patterns as they are written, so it is wrong if effects 38 to 3D change where a song jumps, stops or changes its tempo.

### Jumps

A jump to any line but the next ends all notes. Every pattern then begins anew, also one that plays there too: effects no longer reach the notes before the jump, which may still fade out, and slides and vibrato forget their last parameter.

In the usual mode, without [supertracks](supertracks.md), the start of a pattern makes them forget it too.

## Effects that change patterns

| Effect | Name | Parameter |
| --- | --- | --- |
| 38 | Delete the cell of this line on another track | `XX`: track. `YY`: probability, (`YY` + 1) / 256, so FF is always and 00 is seldom, not never |
| 39 | Move a track down. Cells that leave the end return at the start | `XX`: track. `YY`: lines |
| 3A | Go on with a rhythm that repeats after `YY` lines | `XX`: track. `YY`: lines |
| 3B | Copy a track to the same track of another pattern | `XX`: track. `YY`: the pattern's name |
| 3C | Copy a track from the same track of another pattern | `XX`: track. `YY`: the pattern's name |
| 3D | Write a random value on this line | `XX`: line with the settings. `YY`: track |

- Tracks count from 0. An effect with a track, line or pattern that doesn't exist does nothing.
- They act when the line reaches their cell, from left to right. So 38 silences a note to its right, but one to its left has played already. A delayed cell (1D, 40 to 5F) is read when it is due, so it can be deleted from either side.
- 3A is for a track with a rhythm whose length doesn't fit into the pattern. The part of the rhythm that is missing at the end comes to the start, and the rest of the track follows it, so the next round goes on where this one ended. It does nothing if the rhythm fits, or is longer than the pattern.
- For 3B and 3C, the pattern's name must be two hexadecimal digits with capital letters, such as `0A`. If several have it, the first one counts. Only as many lines are copied as both have.
- 3D takes three values (`XXYY`) from the first track, below each other from line `XX`: the lowest, the highest and the column. Columns are 0 note, 1 velocity, 2 module, 3 controller, 4 effect, 5 `XX`, 6 `YY` and 7 `XXYY`.
- Clones share the changes, because they share the pattern.

**The saved pattern never changes**, unlike in SunVox. The changes are made to a copy, which lasts while the song plays and repeats. Each start of the song begins with the patterns as they are written, and so does an export. The interface shows what is written. During playback, an edit of a track brings back what is written there, and other tracks keep their changes. A pattern whose number of lines or tracks changes loses all of them.

There are limits, so that a song can't keep the audio thread busy: at first, 262,144 cells can be changed at once, and at 125 BPM, 67,108 more with every tick, up to the same number. The first change of a track counts all its lines once more. Changes beyond the limit are left out. Patterns can only change as long as they have at most 4,194,304 cells together.

## Note commands

Commands stand in the note column. The number is what a file stores. 128 to 130 are in SunVox 1.3b; 133 and 140 are in the public header of the SunVox library. 134 was found by trying the numbers with version 2.1.4d of the library, and the behaviour of 133, 134 and 140 was measured with it.

| Number | Shown as | Name | Meaning |
| --- | --- | --- | --- |
| 128 | `===` | Note off | |
| 129 | `x81` | All notes off | For every module |
| 130 | `x82` | Stop everything | Every module falls silent at once |
| 133 | `SP` | Set pitch | A note with the pitch `XXYY`: 0x7800 is C0, 0x100 is a semitone, and lower values are higher. The module's tuning is added |
| 134 | `<<` | Previous track | The rest of the cell belongs to the track before |
| 140 | `XX` | Stop the module | It falls silent at once, with its echoes. Others go on |

- "Set pitch" needs a module number, as a new note does. Without one, only the rest of the cell counts. It starts a new note, or with effect 03 slides there.
- `XXYY` is also the value of the cell's controller and effect.
- "Previous track" can be used on several tracks next to each other: all of them belong to the first track before them. On the first track it does nothing. With a delay (1D, 40 to 5F) the cell is ignored.
- "Stop the module" without a module number stops the one that played last on its track.
- Effects 24 to 29 copy "set pitch" too, with its value. A note in the cell transposes it.

## How they compare

Measured with SunVox 2.1.4d. A pattern played a MultiSynth, whose notes went to Pitch2Ctl and Velocity2Ctl, so pitch and velocity could be read from the level of two amplifiers at every tick. 01 to 06, 08, 0A, 11, 12, 15, 19, 1A, 1C, 1D, 20, 21, 24 to 29, 31, 32, 34 and 40 to 5F give the same, apart from single random choices. Some details:

- SunVox rounds 40 to 5F down to a tick, in songs of any version. This was measured with all 32 steps at every speed from 1 to 31. Imported songs do the same. In songs of our own, these delays are exact, which recordings and imported MIDI files use: at 125 BPM, a tick is 20 ms long. "Delays in whole ticks" in the song's properties changes it. A song that is merged into another takes over that one's setting.
- After a vibrato, the pitch stays where its last tick left it. After an arpeggio, it goes back.
- The vibrato of SunVox is rounded to 1/128 semitone. In 2130 ticks with ten settings, ours differed by one such step in 211 ticks, and was the same in the others.
- A slide to a note without a module number doesn't lead to that note, but back to the last one that had one, with its bend.
- 02 can lead as far below C0 as C0 is below C10, and 01 has to come back from there before the pitch changes. 12 stops at C0.
- Speeds are kept in 16 bits, so 0x4000 is none at all.
- A random choice can hit an empty cell, and then nothing plays.
- 11 and 12 share their memory with 01 to 03.

38 to 3D were compared too, by reading the patterns back from SunVox and by listening to the notes on every line. In 40 songs of two patterns with these effects at random (38 always deleting, 3D with a single value), and 40 with only 39, every line had the same notes. Effect 39 by more lines than the pattern has made SunVox play other notes or crash in some of these songs. Ours counts on from the start.

## Not supported

The import report lists these:

- 33, which synchronises slots of the SunVox library
- Note commands 131 and 132, which stop and start the song, and unknown ones

## Guesses

- When 38 to 3D have replaced a delayed cell, the new one plays at the time of the old one, without its effect.
- Whether SunVox takes the names of clones into account for 3B and 3C wasn't tried. Ours doesn't.
- After 30, sounding notes are released, including those of the same line.
- A jump before the start of the song goes to its first line.
- A bypassed effect goes on working unheard. A bypassed synth is silent.
- "Set pitch" tells modules that go by keys, such as the Sampler, the nearest note.
- After "stop the module", effects of the tracks that played it do nothing until the next note.
- 07 and 09 as a phase were measured with SunVox 2.1.4d, where they do nothing in FM, Kicker, DrumSynth and SpectraVoice. A cycle is the waveform's own, which is half as long for some, such as the saw, and four times as long for the Generator's drawn waveform. For the harmonics of the Analog Generator, 0x20 is a whole cycle.
