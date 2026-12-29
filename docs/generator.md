# Generator

The Generator is ported from SunVox 1.3b. SunVox has added four waveforms, a duty cycle and a waveform that can be drawn since, and has changed three details. Those are written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings, notes and songs, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project.

## What was added

A cycle has 32 steps, except that triangle and saw go through two cycles in that time and the drawn waveform takes 128 steps. All waveforms share one place in the cycle, so a note that changes its waveform doesn't start again.

- **Sines.** With s = sin 2πx, where x is the place in the cycle from 0 to 1: sine is s, half sine is s where it is positive and 0 elsewhere, and absolute sine is |s|. Pulse sine is |s| in the first part of each half of the cycle, as long as the duty cycle / 1024 of that half, and 0 in the rest. A note begins at x = 0 of them, and four steps into the older waveforms.
- **Duty cycle.** From 0 to 1022, at first 511. The square wave is low for (duty cycle + 1) / 1024 of its cycle, so 511 is the square of 1.3b.
- **Drawn waveform.** 32 signed bytes in data block 0. Without it, the module plays the fixed waveform of 1.3b.

## What depends on the song's age

SunVox looks at the version with which a song was begun. Its files have no setting for that, so our importer sets options of the module, in data block 1, which SunVox doesn't have. New Generators have none of them.

| Option | For songs begun before | Then | Now |
| --- | --- | --- | --- |
| Envelope times | 1.9.6.0 | The length in frames is divided by 1024 and rounded down first, so times below 6 at 44100 Hz take a single frame, and the others are up to half too short | Attack and release take setting / 256 seconds |
| Modulated square | 2.0.0.5 | Modulation makes a square wave quieter, because the volume applies twice | The volume applies once |
| Voice order | 2.1.3.1 | If no voice is free, a note takes the one after the last | The next voice that has been released comes first |
| Envelope levels | 1.0 | The envelope has 1024 levels | 32768 levels |

The last one is about songs of 1.3b, where we follow the archive. SunVox 2 plays them with 32768 levels as well.

One change concerns songs of every age: effects 07 and 09, which 1.3b ignored here, set the phase of the waveform. See [pattern-effects.md](pattern-effects.md).

## How it compares

Songs of 12,000 frames with random settings, notes and changes were compared sample by sample: with ten events each, 100 or more for each of the versions 1.3, 1.9, 1.9.6, 2.0.0.5, 2.1.3.0, 2.1.3.1 and 2.1.4.3 at 44100 Hz, and 60 more each at 48000 and 96000 Hz with the newest. Another 200 changed the waveform and panning of single notes. The largest difference was below 1e-6, apart from single frames, about one in three runs: SunVox can play one more frame of a note that ends, depending on the size of its audio buffer, as 1.3b did. We never play it.

`feedback.sunvox` and `feedback2.sunvox`, two songs that come with SunVox and lead a Generator through a loop, are the same to within 0.00001 for as long as they last.

The comparison needs the SunVox library, so the tests don't repeat it. `tests/generator_test.cpp` holds single figures from it. With the options for the oldest songs, the Generator is still equal to the archived one, as the reference comparison shows.

## Differences and guesses

- The white noise has its own numbers. Its level is the same.
- Changes of volume and panning are smoothed. SunVox's jump. The comparison was made without smoothing.
- A change of the drawn waveform replaces the module, which cuts its notes.
- Other synths may depend on the song's version in the same way. The [SpectraVoice](spectravoice.md), the [Kicker](kicker.md) and the [FM](fm.md) do. In the [Sampler](sampler.md), the [Analog Generator](analog-generator.md) and [FMX](fmx.md), only the voice order was found to.
