# DrumSynth

SunVox 1.3b didn't have this drum machine, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings and notes, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project.

## What it does

Each octave is a kit of its own, and the note within the octave picks the drum: C to D# are bass drums, E to F# hi-hats, and G to B snare drums. Notes above the tenth octave play its highest drum. A module's finetune doesn't move a note to another drum.

A drum takes its settings when it starts, and sounds to its end: note off and slides are ignored. Only the volume and the four pannings reach a drum that is already sounding. A note's own panning is added to the module's.

Drums are made at 44100 Hz. At other sample rates, a cubic curve (Catmull-Rom) through four frames joins them, with a step that has 16 fractional bits, as in the [FM](fm.md).

**Bass drums** are a state variable filter without damping, struck once: the band starts at 1, and each frame takes f × low from the band and then adds f × band to the low output. It runs in whole numbers, with f in 1/32768. A click comes first, in which f moves in a straight line from its starting value to that of the drum; it takes 8, 58, 208 or 408 frames. Then f falls in a straight line. Most kits have a second, shorter part of 3000 frames at the length 64.

| Kit (octave) | f at the start | f after the click, with T = tone² × 4000 / 65536 | Frames at length 64 |
| --- | --- | --- | --- |
| 1, 2, 3, 4 | 10000, 0, 5000, 32768 | 400 + T | 3000 |
| 5 | 32768 | 200 + T | 6000 |
| 6 | 32768 | 200 + T; rises again after 3000 frames | 4500 |
| 7 | 32768 | 200 + T | 6000 |
| 8, 9 | 32768 | 400 + 2T | 6000 |
| 10 | 20 + tone² / 2 | about the same | 10000 |

The level is a mix of two envelopes, and "bass power" goes from one to the other. In the first four kits, the weak one is silent after the click.

**Hi-hats** are white noise, differenced once (E) or twice (F), with an envelope of straight lines. F# is F, four times as short.

**Snare drums** are white noise through a state variable filter of frequency (100 + 22000 × (tone / 256)²) / 32768. G and A take what is near that frequency, A with twice the damping; G# takes what is above it; A# and B are like G, each with noise of its own. In most kits the filter's frequency follows the volume envelope, down to 100 / 32768. In the sixth and seventh it stays, and in the tenth it follows the envelope of the ninth.

Every hit of a drum sounds the same, because the noise starts again each time.

## How it compares

At 44100 Hz, with default settings unless said otherwise:

| Drums | Difference from SunVox |
| --- | --- |
| Bass, kits 1 to 5 | below 0.6 % (RMS), over the whole note |
| Bass, kits 6 to 9 | below 4 % |
| Bass, kit 10, C | 7 % |
| Snare drums, fed with SunVox's noise | below 5 %, over the first 3800 frames |
| Hi-hats, fed with SunVox's noise | below 1 % in kits 4 to 7, 9 and 10 (F#: 4 %); up to 20 % in the others, where corners are a frame or so off |
| Length of every drum | within 55 frames |

At 48000 and 96000 Hz, this curve through SunVox's own frames at 44100 Hz gives what it plays there, to within 0.0000002, for all eleven drums that were tried.

Our noise isn't SunVox's, so hi-hats and snare drums don't match sample by sample; only their filters and envelopes do.

The comparison needs the SunVox library, so the tests don't repeat it. `tests/drum_synth_test.cpp` holds single figures from it.

## Differences and guesses

- **The bass drums C#, D and D# of the tenth kit are wrong.** After the longer click, SunVox sweeps down faster than we do, by a rule that wasn't found.
- A change of velocity reaches a sounding drum, which wasn't checked in SunVox.
- "All notes off" and "stop" cut the drums.
- Which drum a new note replaces when all voices are busy wasn't compared.
