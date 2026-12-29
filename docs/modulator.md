# Modulator

SunVox 1.3b didn't have this module, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box, as the [other effects](effect-modules.md) were. The manual describes three types of modulation; this version of SunVox has eleven.

## Inputs

The first link that is there is the carrier. The others are modulators. Links that were removed don't count. Without a modulator the carrier passes through, in every type. A modulator that is linked but silent counts as zero.

Each channel works with its own channel of the modulators. "Mono" takes the left one of every input, for both outputs. The volume comes last.

## Types

c is the carrier and m a modulator. Apart from the phase types, every modulator is applied to the result of the one before, in the order of the links. So two modulators in amplitude modulation multiply, though the manual speaks of mixing them.

| Type | Name | Result |
| --- | --- | --- |
| 0 | amplitude | c × m |
| 1 | phase | c, delayed by (1 + m) / 2 of the longest delay |
| 2 | absolute phase | c, delayed by \|m\| of the longest delay |
| 3 | add | c + m |
| 4 | subtract | c − m |
| 5 | min | the smaller of c and m |
| 6 | max | the larger of c and m |
| 7 | and | bitwise |
| 8 | xor | bitwise |
| 9 | quieter | m if \|m\| < \|c\|, else c |
| 10 | louder | m if \|m\| > \|c\|, else c |

The names of types 3 to 10 are ours; SunVox's library only gives their numbers.

The bitwise types treat a sample as a 16 bit number: it is multiplied by 32768, cut towards zero and clipped to the range.

## Phase modulation

Here the modulators are added up first, and the delay is kept between none and the longest. "Max PM delay" sets the longest: 40 ms, 80 ms, 0.2, 0.5, 1, 2, 4, 8, 16 or 32 seconds, less one frame. Between frames, the interpolation takes the earlier one, a straight line, or a Catmull-Rom spline.

The delay line only takes in sound, and only moves on, while one of the two phase types is selected. Sound that was in it is still there when the type returns.

A new "Max PM delay" takes effect when the module is prepared again, which an edit does. A pattern can only make it shorter than that during playback.

## How it compares

20,000 frames of noise or a slow sine at 44100 Hz, with one to three modulators and random settings, sample by sample, without smoothing. Also shorter runs at 48000 and 96000 Hz. SunVox's library doesn't run below 44100 Hz.

| Type | Largest difference |
| --- | --- |
| all but the phase types | none |
| phase, interpolation off | none, except where the delay is within 0.003 of a whole frame |
| phase, linear or spline | 2e-3, growing with the delay: SunVox seems to compute it less exactly |
| phase, spline, delay under one frame | up to 0.25, see below |

The comparison needs the SunVox library, so the tests don't repeat it. `tests/effect_modules_test.cpp` holds single figures from it.

## Differences and guesses

- Below a delay of one frame, a spline would need a frame that hasn't arrived. SunVox reads an old one from the far end of its buffer; we use the newest again.
- Below 44100 Hz, the longest delay keeps its length in time. SunVox has no such rates to compare with.
- A link that is left out because it closes a loop counts like a removed one.
- Where the delay line starts after a change of "Max PM delay" during playback.

## Known limit

A delay of 32 seconds takes about 12 MB at 48000 Hz, for each module that has that setting. Nothing limits how many a file may ask for.
