# Vorbis player

SunVox 1.3b didn't have this module, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given files, settings, notes and songs, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project, apart from the single figures in `tests/vorbis_player_test.cpp`.

## What it does

Data block 0 holds a whole OGG file. A note plays it from the beginning, with the velocity as its volume.

- **Original speed** plays the file at its own rate, whatever the note is. Turned off, the note, finetune and transpose decide, as in the Sampler: with a transpose of 16 semitones and a finetune of 100, C-5 plays 44100 frames per second. Turning it on or off counts at once.
- **Finetune** has 128 units per semitone, but only every second one makes a difference. Finetune and transpose count from the next note on.
- **Interpolation** is a straight line between two frames. Without a change of speed there is none.
- **Polyphony** allows up to four notes. If all are busy, a new one takes the voice after the last one that began.
- **Repeat** goes on with the first frame after the last one. Without it, a file that is interpolated ends one frame early.
- **Ignore note off** lets each note play to its end. The commands that silence everything still do.
- A note off ends the sound at once.
- The effects 07 and 09 set the place in the file. Beyond its end, the note is over, or begins anew if it repeats.

When a file is loaded in the interface, finetune and transpose are set so that C-5 plays it at its own speed, as in SunVox.

## How it compares

Random files with 300 to 9000 frames, mono or stereo and with 8 to 48 kHz, were played for 14,000 frames with random settings, and compared frame by frame. The events were notes, note offs and changes of all settings.

| Sample rate | Events | Runs | Within 0.0004 |
| --- | --- | --- | --- |
| 44100 | 0 to 4 | 300 | all |
| 44100 | 6 | 300 | all but 2, where one or two frames at a note's end differ |
| 44100 | 12 | 300 | all but 3 |
| 48000 and 96000 | 6 | 250 | all |
| 44100, songs begun with 1.3 and 1.7.4 | 5 | 200 | all |

So the version of the song makes no difference. In two of the three runs, the polyphony falls while several notes sound. In the third, "Ignore note off" is turned off before a track that already has two notes gets another one; SunVox then seems to end the older of the two, and we end the newer.

The remaining difference comes from decoding: SunVox gets values with 16 bits, which can be off by one or two. Ours are rounded to 16 bits after exact decoding.

In a local check, SunVox's example song for this module had the same level over time as in SunVox, with a correlation above 0.9999.

The comparison needs the SunVox library, so the tests don't repeat it.

## Differences and guesses

- SunVox decodes the file while it plays. We decode all of it when the song is loaded, so that the audio thread has nothing to allocate, and a jump costs nothing.
- Changes of volume and velocity are smoothed. In SunVox they are steps, so the comparison left out the smoothing.
- Of more than two channels, the left and right one are played.

## Known limits

- A minute of stereo sound at 44100 Hz takes about 10 MB of memory for each module, and four minutes take most of a second to decode. That happens again whenever the module is replaced, such as when another file is loaded.
- A file may have up to 2^28 values, and nothing limits how many such modules a song has.
