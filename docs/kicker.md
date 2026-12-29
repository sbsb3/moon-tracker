# Kicker

The Kicker is ported from SunVox 1.3b. SunVox has added a sine since and changed the envelope, the boost and the square wave. Those changes are written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings, notes and songs, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project, apart from the single figures in `tests/kicker_test.cpp`.

## What was added or changed

- **Sine.** A cosine, whose cycle is twice as long as that of the triangle. A note begins at its top, or with "Anticlick" a quarter of the cycle later, where it is 0.
- **Square.** Volume and velocity apply twice, so half the volume gives a quarter of the level. The panning applies once.
- **Boost.** Is added to the envelope, but is never more than seven times its level, so that a slow attack stays one. In 1.3b, the boost was there at once.
- **Envelope.** The volume follows it in 65536 steps instead of 1024. The pitch still has 1024.
- **Voices.** If no voice is free, a note takes the one after the last. Unlike in the Generator, voices that have been released don't come first, whatever the song's version is. After the polyphony has fallen, the search for a voice begins anew; in 1.3b, the next note could be lost.

## What depends on the song's age

As with the [Generator](generator.md), the importer sets options, here in data block 0, which SunVox doesn't have. New Kickers have none of them.

| Option | For songs begun with | Then | Now |
| --- | --- | --- | --- |
| Envelope times | versions before 1.9.6.0 | Rounded down in steps of 1024 frames | Attack and release take setting / 256 seconds |
| Boost | 1.7.0.1 to 1.9.5 | A 64th of it counts | All of it counts |
| Envelope and boost as in 1.3b | versions before 1.0 | None of the changes above | All of them |

The last one is about songs of 1.3b, where we follow the archive, as the reference comparison shows. SunVox 2 plays them in the new way, but with the old envelope times.

## How it compares

Runs of 12,000 frames with random settings and notes were compared frame by frame. All but the first row had ten events each, which were notes and changes of everything but volume and panning.

| Song begun with | Sample rate | Runs | Within 0.0001 |
| --- | --- | --- | --- |
| 2.1.4, a single note | 44100 | 150 | all |
| 2.1.4 | 44100 | 300 | all |
| 2.1.4 | 48000 and 96000 | 200 | all but 2 |
| 1.3, 1.8 and 2.0 | 44100 | 300 | all |

Single frames beyond that weren't counted: they are edges of the square, and the last frame of a note, which SunVox can play and we never do. In one of the two runs that differ, the polyphony changes while notes sound; the other wasn't explained.

The comparison needs the SunVox library, so the tests don't repeat it. With the options for the oldest songs, the Kicker is still equal to the archived one, as the reference comparison shows.

## Differences and guesses

- SunVox spreads changes of volume and panning over some hundred frames. We smooth them in our own time, so the comparison left them out.
- A voice that is left out because the polyphony falls stands still, and goes on if the polyphony rises again. SunVox can do something else with such voices.
- A new Kicker has the triangle, the default of 1.3b. In SunVox 2 it has the sine.
- When a single note changes its waveform, the volume of the new one counts at once, or within our smoothing time.
