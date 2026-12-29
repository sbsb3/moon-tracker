# Event modules

Modules that send notes or controller changes to the modules that they are linked to, instead of sound. SunVox 1.3b had none of them, so they are written from the description in the SunVox manual. The controllers' numbers, ranges and defaults and the layout of their data come from the file format that [Radiant Voices](https://github.com/metrasynth/radiant-voices) documents. All of them have been [compared with SunVox](#how-they-compare), though not with every setting. [Guesses](#guesses) lists what is still open.

## How events travel

- Events use the same links as sound. A module gets them in the same block at the same frame, after the events that patterns send there at that frame.
- Each link has a port, its place among the outputs of the module that it comes from. MultiCtl has settings for each port, and MultiSynth can choose one. SunVox stores the ports in `SLnK`, and leaves that out if all are 0; we keep them as `input_ports`. In 37 real songs with 5202 links, no two links claimed the same port.
- The receiver's own tuning applies, as if a pattern played it.
- A muted or bypassed event module sends nothing, but still ends the notes that it began. With solo, the synths that it plays are heard too.
- When an edit removes a link or a module that sends notes, its receivers release all their notes, so that none hangs. Notes that a pattern plays there directly end too.
- A block of at most 256 frames holds 8192 events between modules. Beyond 6144, only those that end notes get through. That takes chains that multiply events many times.
- A module that doesn't reach the output, through sound or events, isn't run.

## Links to controllers

SunVox doesn't have these. A link can lead to a single controller of a module, instead of to the module as a whole. `input_targets` holds the number of the controller.

- Only values travel over such a link, neither notes nor sound. They come from MultiCtl, Sound2Ctl, Pitch2Ctl, Velocity2Ctl, and from a MetaModule whose song sends some.
- The controller of the link takes the place of the one that the sender names in `OUT controller` or in a MultiCtl's table. The other settings, such as `OUT min` and `OUT max`, still apply. If a MultiCtl has several targets for a link, only the first one counts.
- Two modules can have several links, if each leads to another controller. One of them can lead to the whole module.
- A value replaces the controller's, as one from a pattern does, and the last one wins. The song keeps the value that the slider has.
- A value arrives in the same block at its frame, so these links must not close a loop, not even between two Feedback modules.
- MultiSynth doesn't count such links among its outputs, because no notes go there.
- With solo on the sender, the module whose controller it moves isn't heard for that reason alone.
- The output has no controllers. Neither can a link lead to controllers that only count when a module begins, or that patterns can't reach: the interface doesn't offer them.
- Modules can't go into a MetaModule if such a link would cross its edge.

In the interface, "Connect to a controller" (Ctrl+Shift+J) asks for the receiver and then for the controller. "Moved by" in the menu of a controller does the same from the other end. Doing it again removes the link. In the module view, these links have an empty arrow and the name of the controller. For modules whose controllers come from their data, such as a MetaModule, they show the number.

## The modules

| Module | What it does |
| --- | --- |
| MultiSynth | Passes notes on with another pitch and velocity, also by its three curves or at random, to all outputs or to one of them |
| Glide | Passes notes on and slides from each to the next, by track or for all together |
| Ctl2Note | Plays the note that belongs to its `Pitch` controller |
| MultiCtl | Changes one controller or more in each module that it is linked to |
| Pitch2Ctl | Changes a controller by the pitch of the latest note that is held |
| Velocity2Ctl | Changes a controller by the velocity of the latest note that is held |
| Sound2Ctl | Changes a controller by the level of its input |
| Pitch Detector | Plays the pitch that it hears in its input; see [pitch-detector.md](pitch-detector.md) |
| Delay | An effect that also sends notes on later, and repeats them with feedback |

Values for controllers mean the same as in patterns: 0 to 0x8000 is the whole range of most controllers, while lists and switches take the value itself. So do some numbers: the octave, factor and divisor of Glide, the first note, range and transposition of Ctl2Note, the first note and range of Pitch2Ctl, every `OUT controller`, and the tempo of a MetaModule.

## How they compare

Measured with SunVox 2.1.4d at 44100 Hz. A pattern played into one module, and what it sent was read from the level of an amplifier. Then both engines rendered the same song.

- **Glide.** A new note slides from the pitch of the note that began last, on whichever track, unless it is the first one or "Reset on 1st note" says otherwise. The clock moves the pitch, also with a response of 1000. `Response` r covers r / 1000 of the way that is left in each step. `Pitch scale` applies to the pitch setting only.
- **Glide without polyphony** plays a single note for all that are held. A further one only slides it there: it doesn't begin again and keeps its velocity. When the latest note ends, it slides back to the one before. Turning polyphony on or off ends all notes.
- **MultiCtl.** `Response` r covers (r / 1000)² of the way in each step. Gain, quantization and offset give the same values.
- **Pitch2Ctl, Velocity2Ctl.** When the latest note ends, the one before counts again if it is still held. "At note off" applies when none is left. In the mode "frequency", Pitch2Ctl sets the controller to the note's frequency in Hz, whatever its range is: C4, with 261 Hz, sets a filter from 0 to 14000 Hz to 261, and an LFO whose unit is Hz too. OUT min and OUT max are where the ends of the controller's range go, so the frequency only stays true if they are 0 and 32768. Two modules with different ranges get different values. This was measured with 13 types of modules, and with 8 of them in songs of version 1.9.5 too. The offset of Velocity2Ctl doesn't lead beyond OUT min and OUT max.
- **Ctl2Note.** The pitch isn't rounded to semitones. If changes start notes, they start one only while none sounds, and slide it otherwise. If they don't, a note keeps the pitch that it began with.
- **Sound2Ctl.** HQ is the average level since the last step. `Smooth` s keeps s / 256 of the level before, and slightly less than all of it at 256. In LQ, SunVox reads the frame beside ours.
- **MultiSynth.** Transposing, finetuning and velocity give the same notes. Its phase sets that of an Analog Generator, a Generator or an FMX; see effect 07 in [pattern-effects.md](pattern-effects.md).

Modules that change an amplifier do so without a fade in SunVox, and with one of 5 ms in ours.

## The Delay

A Delay sends the notes that it gets to the modules after it, with their pitch, velocity and sample offset, once "Delay left" is over. The right channel's settings don't matter. This was measured with SunVox 2.1.4d, and a song with such notes came out the same to within 0.00001.

- The velocity (0 to 256) is multiplied by wet / 256 and volume left / 256, rounded down each time, and at most 256. Dry does nothing: no note gets through without a delay. A note whose velocity becomes 0 is still sent.
- With feedback, notes repeat after each further delay, with the velocity times feedback / 32768, rounded down, until it is 0. Its sign and the all-pass filter don't matter.

Differences:

- When the time changes, the notes on their way move with it, and those that are overdue come at once. SunVox can lose them, also the ends of notes that sound.
- "All notes off" ends the notes that sound and forgets the others at once. SunVox delays it like a note.
- Notes don't repeat if the delay is shorter than 64 frames.
- At most 1024 events can be on their way, and 256 notes can sound. More notes are left out, but never the end of one that began.

## Not supported

- Recording notes or values into a pattern: `Record notes` of Ctl2Note and Pitch Detector and `Record values` of Sound2Ctl do nothing.
- MultiSynth's output mode can't be changed by patterns (controllers 0x70 to 0x75).

## Guesses

Common:

- Glide, MultiCtl and Sound2Ctl work at most once in 16 frames, whatever their sample rate says.
- A `Response` of 0 counts as 1.

MultiSynth:

- Random pitch goes up or down by at most its value. Random velocity takes away up to its share.
- Between two notes, the pitch curve is a straight line. Transposing and finetuning come after it.
- With "always play C5", slides still move the pitch.
- While a scale is recorded, notes aren't played. Notes halfway between two of the scale go down.
- The random modes 1 and 2 are the same. Mode 3 never chooses the same output twice in a row.
- "Add missed note offs" changes nothing, because our sequencer always ends a note before the next one on its track.

Glide:

- Without polyphony, changes of velocity and sample offsets count only from the latest note that is held.

MultiCtl:

- The gradual change applies to the value itself, before gain, curve and quantization.
- Loading a song sends nothing. Changes of gain, quantization or offset send the new values at once.

Sound2Ctl:

- With "Absolute" off, silence is in the middle of the range.
- Mono listens to the left channel only, and stereo to both.
- "Send only changes" is on where a file doesn't say.

Pitch2Ctl and Velocity2Ctl:

- They remember at most 64 held notes.
- Above 32768 Hz, the frequency stays the same.

Ctl2Note:

- `State` is on while a note sounds, and turning it on starts one. A state that is on in a file starts nothing.
