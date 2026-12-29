# Filter Pro

SunVox 1.3b didn't have this module, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings and test signals, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project. The filters turned out to be those of Robert Bristow-Johnson's published [Audio EQ Cookbook](https://www.w3.org/TR/audio-eq-cookbook/).

## How it works

**Filters.** Up to eight identical biquads in a row, in direct form I, in 64-bit arithmetic. The roll-off sets their number; a peak and the two shelves are always one. The 6 dB types are one-pole filters with a pole at exp(−2πf / rate).

**Frequency.** The finetune is added to the frequency in 1/1000 Hz. With the exponential scale, the result is then squared and divided by 22000. Then come the scale in percent and the limits of 0 and 22000 Hz. Below 44100 Hz, frequencies stop at 22000 × rate / 44100 Hz, so that the filters stay stable. SunVox's library doesn't run at such rates, so this is ours.

**Q** is (setting / 16384)⁴, at least 0.00001. Low-pass, high-pass, band-pass (not the one with a constant peak) and all-pass filters share a Q above 1 between their stages: each gets its root.

**Gain** runs from −24 to 24 dB. **Volume** scales the mix of input and filtered sound.

**Response.** Volume, frequency, Q, gain and mix move 200 times a second, each time by response / 1000 of the way that is left. All but the frequency get at least one unit of their controller nearer each time. At 1000, a change takes effect where it happens.

**Modes with smoothing.** When the coefficients change and the response is below 1000, the old filter goes on beside the new one, which starts with its state, and fades out in a straight line until the next step.

**Starting over.** Another type or number of stages starts from silence. So does a biquad whose frequency falls to less than half of what it was.

**LFO.** It adds up to 11000 Hz × amplitude either way. The frequency that it swings around is moved as far as needed to keep the whole swing between 0 and 22000 Hz. It takes 512 positions in a cycle, and 511 values. The waveforms are a sine (the table of the archive's LFO), a rising and a falling saw, a square and a random value for each half cycle. In ms and Hz it moves 1000 times a second, and in the other units 200 times. Each step shows the phase of the one before it, so a restart shows its first value twice. The Filter has the same LFO, in `src/modules/filter_lfo.cpp`. Unit 0 moves frequency / 8192 of a cycle at each step. A note and "Set phase" restart the cycle.

## How it compares

At 44100 Hz, with noise in one channel and a sine in the other, over random settings:

| Runs | What changed | Largest difference |
| --- | --- | --- |
| 44, all types and modes | nothing | 4e-7 |
| 11, up to 8 stages | nothing | 5e-7 |
| 24 | controllers, three times, with every response | 5e-5 |
| 10, modes with smoothing | a large fall in frequency | below 1e-6 |

With the LFO on, single samples differ by up to 0.4, because SunVox's steps fall at other frames than ours: its clock runs from when the module was made, and it also recalculates at the start of each audio buffer and song tick. The values that the LFO goes through were compared through the 6 dB low-pass filter, and follow the same positions.

The comparison needs the SunVox library, so the tests don't repeat it. `tests/effect_modules_test.cpp` holds single figures from it.

## Differences and guesses

- SunVox's recalculation at the start of a buffer would make the output depend on the block size, so it isn't copied.
- After "Set phase" to a value other than 0, SunVox can be one of the 512 positions behind where a step should land exactly on one.
- The random waveform has its own numbers.
- A frequency of 0 is taken as 0.001 Hz, which keeps the filters stable.
- An LFO frequency of 0 stands still.
- Where the LFO's phase is after a change of its unit, and what a note does to a filter's state, weren't measured. Ours keeps both.
