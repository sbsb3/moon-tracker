# SpectraVoice

The SpectraVoice is ported from SunVox 1.3b. SunVox has added twelve types of harmonics, a larger wave and more voices since, and has changed a few details. Those are written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings, notes and songs, and its output was recorded. A Fourier transform of that output gives the level and the phase of every place in the spectrum. Nothing was decompiled, and neither the library nor its output is part of this project, apart from the single figures in `tests/spectravoice_test.cpp`.

## Harmonics

A harmonic spreads around its frequency, by its width, with a level for each of 256 steps. Step 128 is its frequency. Numbers are those in the file; divisions round down.

| Type | Name | Levels |
| --- | --- | --- |
| 0 to 6 | Half sine, square, organs, sine | As in 1.3b |
| 7 | Random | Full at step 127, half at the two beside it, and full at eight random steps. The width is the seed |
| 8 | Triangle 1 | Twice the distance from the nearer end |
| 9 | Triangle 2 | That of triangle 1, squared twice |
| 10 to 13 | Overtones 1 to 4 | Triangle 2 at up to 16 multiples of the frequency. Each has 80, 60, 50 or 25 % of the volume of the last, until that is 0 |
| 14 to 17 | Wide overtones 1 to 4 (1+ to 4+ in the manual) | The same, but the width grows by 8, 9, 10 or 11 each time |
| 18 | Metal | See below |

Metal is a half sine as wide as the whole spectrum, of which only random lines remain. At every place, a random number from 0 to 255 decides whether there is one: 11 of the 256 numbers give a line in a wave of 4096 steps, and two fewer with each doubling. A second number r makes its level r² / 255. The seed is the width plus the number of the harmonic, counted from 0. Afterwards, the lowest 64th of the wave's places fade out with the square of the frequency, together with all harmonics before this one.

All random numbers come from the generator that 1.3b has for the phases.

Resolution 5 is a wave of 131072 steps, and there can be 32 voices.

## What depends on the song's age

As with the [Generator](generator.md), the importer sets options, here in data block 4, which SunVox doesn't have. New SpectraVoices have none of them.

| Option | For songs begun before | Then | Now |
| --- | --- | --- | --- |
| Envelope times | 1.9.6.0 | Rounded down in steps of 1024 frames | Attack and release take setting / 256 seconds |
| Voice order | 2.1.3.1 | If no voice is free, a note takes the one after the last | The next voice that has been released comes first |
| Wave and envelope as in 1.3b | 1.0 | The envelope has 1024 levels, the wave can have a constant part, and silent harmonics change the phases of those after them | 32768 levels, no constant part, and silent harmonics don't count |

The last one is about songs of 1.3b, where we follow the archive, as the reference comparison shows. SunVox 2 plays them in the new way.

## How it compares

- **Waves.** 154 waves with 1 to 16 random harmonics of all types were compared step by step, in all resolutions. The largest difference was 2 of 32768 up to resolution 2, and 8 above that, where the rounding of the Fourier transform adds up.
- **Notes.** 120 runs of 12,000 frames with random settings and 20 events each, half of them in songs of version 2.0, were compared at 44100 Hz, without changes of volume, panning and mode. Of these, 109 were the same to within 0.005, apart from single frames at the end of notes. Levels can differ by 0.5 %, because SunVox 2 rounds volumes less. Where the others differ, it is by little, or for up to 140 frames after a note takes a voice that still sounds.

## Differences and guesses

- SunVox fades out the voice that a new note takes; ours is cut.
- SunVox spreads changes of volume and panning over some hundred frames, and fades the right channel in when a mono mode ends. We smooth volume and panning in our own time, and the right channel is there at once.
- Changes of the harmonics through SunVox's library had no effect until the song was loaded again. Ours have none before the module is prepared again. Whether SunVox's own interface does more wasn't tried.
- Sample rates other than 44100 Hz weren't compared.
