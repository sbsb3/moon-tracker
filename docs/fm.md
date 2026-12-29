# FM

The FM is ported from SunVox 1.3b. SunVox has the same controllers today, but computes the sound more exactly. The differences are written from what SunVox 2.1.4d does when it is used as a black box: its library was given settings, notes and songs, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project, apart from the single figures in `tests/fm_test.cpp`.

## What was changed

- **Sine.** 1.3b reads both oscillators from a table that is a little too quiet and has steps. Now they are exact sines. That is easy to hear with much modulation or feedback, because each oscillator shifts the next by up to 8 cycles, so that a small error grows.
- **Levels.** Envelopes, volume and panning aren't rounded any more. The scaling per key still is, to 128 levels.
- **Release of the modulator.** 0 lasts as long as 1, which is 256 frames. After its end, the modulator is silent; 1.3b went through the last step again and again.
- **Notes that take a voice.** If the attack of the carrier isn't 0, a note that takes the voice of another fades in over 32 frames, while the last frame of the other fades out. 1.3b cuts the old note.
- **Sample rate.** The sound is still made at 44100 Hz. At other rates, a cubic curve (Catmull-Rom) joins the frames instead of a straight line.

## What depends on the song's age

As with the [Generator](generator.md), the importer sets options, here in data block 0, which SunVox doesn't have. New FMs have none of them.

| Option | For songs begun before | Then | Now |
| --- | --- | --- | --- |
| Voice order | 2.1.3.1 | If no voice is free, a note takes the one after the last | The next voice that has been released comes first |
| Sine as in 1.3b | 1.0 | None of the changes above | All of them |

The last one is about songs of 1.3b, where we follow the archive, as the reference comparison shows. SunVox 2 plays them in the new way, but with the old order of voices.

## How it compares

Runs of 12,000 frames with random settings and notes were compared frame by frame. Those with changes had ten events each: notes, their ends, and changes of everything but volume, panning and mode.

| Song begun with | Sample rate | Events | Runs | Within 0.0001 | Largest difference |
| --- | --- | --- | --- | --- | --- |
| 2.1.4 | 44100 | a single note | 200 | 188 | 0.0004 |
| 2.1.4 | 48000 | a single note | 200 | 189 | 0.0003 |
| 2.1.4 | 96000 | a single note | 200 | 194 | 0.0003 |
| 2.1.4 | 44100 | ten more | 200 | 181 | 0.001, but 0.005 in a single frame of one run |
| 2.1.0 | 44100 | ten more | 200 | 181 | the same |

With ten more events at 48000 Hz, only 56 of 200 runs were within 0.0001; see below.

The comparison needs the SunVox library, so the tests don't repeat it. With the options for the oldest songs, the FM is still equal to the archived one within the tolerance of the reference comparison.

## Differences and guesses

- With much feedback, both engines magnify their smallest rounding errors, so single frames can differ by up to 0.001.
- At other rates than 44100 Hz, a note or change that comes while others sound takes effect up to a few frames earlier or later than in SunVox. A first note after silence begins at the same place.
- Changes of volume and panning are smoothed in our own time, so the comparison left them out. Changes of the mode while notes sound were left out too; one of them differed.
