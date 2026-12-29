# FFT

The FFT takes its input apart into frequencies, changes these, and puts them together again. SunVox 1.3b didn't have it, so there is no source to port: it is written from the manual and from the output of the SunVox 2.1.4d library, used as a black box.

## Frames

- A frame has as many samples as the buffer, N, and one begins every N, N / 2 or N / 4 samples, as the overlap says. The sound comes out N samples later.
- **Windows.** Without overlap there is none. With 2x, the output of a frame is multiplied by a Hann window, h(i) = (1 − cos(2πi / (N − 1))) / 2. With 4x, its input is as well, and the output by 2/3, since the squares add up to 1.5. These windows don't add up to exactly 1, so the level moves by up to 2.5 % with the smallest buffer.
- **Feedback.** The output of a frame, with the volume but without a window, is added to the next frame of the input, behind its window. So the echo comes every N / overlap samples, not every N.
- **Mono** takes the left channel.

## What happens to a frame

X(k) are the places of the spectrum, from 0 to N / 2, and v is a controller as a share of its maximum. In this order:

1. **Noise reduction** removes every place whose level, 2|X(k)| / N, is below v.
2. **Frequency spread** takes the content of each place from another one, at random up to v × N / 16 places away, rounded towards the place itself. The ends of the spectrum stop it.
3. **Phase gain** multiplies the phases, from −π to π, by the controller / 16384.
4. **All-pass filter** adds 2πv to all phases, **Random phase** another number from −πv to πv to each, and **Random phase (lite)** one number from 0 to 2πv to all of a frame.
5. **Frequency shift** moves all places by (controller − 4096) × N / 8192, rounded towards 0. What leaves the spectrum is lost. The phases go on turning from frame to frame as those of the new frequencies would.
6. **Deform 1** multiplies the phase of place k by k × v, again counted from −π to π.
7. **Deform 2** is a limiter. With c = (1 − 0.9 v)⁴, a level above c becomes c, and then all are multiplied by c^(−7/8).
8. **Filters.** The place of a cutoff is v × N / 2, rounded down. The high-pass removes the places up to its own, but not 0 if that is its place. The low-pass removes its own and those above. If the low-pass is the lower one, both remove what is between them instead.
9. **Volume.**

Steps 2 to 4 and 6 leave the lowest and the highest place alone, and Deform 2 the lowest one.

**Sample rate.** At another rate than that of the song, the sound goes through a cubic curve on the way in and out (Catmull-Rom), without a filter. High tones therefore fold back, as in SunVox. This takes three frames and three samples of the other rate more.

## How it compares

Noise with a sine on the left and with a square on the right went through both, with random settings. "Different" means by more than 0.0001 of the level in some frame, unless another limit is given.

| Settings | Rate of the song | Runs | Different |
| --- | --- | --- | --- |
| Fixed, without shift and deform 1 | 44100 | 40 | none, at most 3e-5 |
| 6 changes, without these and feedback | 44100 | 40 | none, at most 2e-5 |
| 6 changes, without these | 44100 | 40 | 1 |
| 6 changes, with shift, without deform 1, limit 0.003 | 44100 | 40 | 2 |
| 6 changes, with everything, limit 0.03 | 44100 | 40 | 16 |
| Fixed, module at 11025 and 22050 Hz | 44100 | 70 | 1, by 0.00011 |
| 5 changes, module at 22050 Hz | 44100 | 35 | 4 |
| 6 changes, module at 96000 Hz | 96000 | 20 | 4 |

The cases that were looked at have these reasons:

- Phase gain and deform 1 multiply the rounding, and jump where a phase passes from π to −π. With feedback, or with much of deform 2, that grows into another sound. SunVox also turns the phases of a shift by about 0.0001 too much.
- When the module resamples, a change can count from the next frame in one and from the one after it in the other.

The random settings can't be compared directly. Level, spectrum and similarity from one frame to the next were about the same in the settings that were tried.

Two of SunVox's example songs use the module. Three of the five modules in them are silent in the first 25 seconds. The others follow SunVox's as closely as the sound that they get does (correlations of the level of 0.94 and 0.97; for what they get, 0.89 and 0.95 in the first and 0.97 in the second). Something before them in these songs plays differently.

`tests/fft_test.cpp` holds single figures from SunVox. The comparison itself needs its library, so the tests don't repeat it.

## Differences and guesses

- After a change of the sample rate, the buffer or the overlap, ours begins anew with silence. SunVox goes on with what is in its buffers, which gives a short burst of wrong sound.
- At rates that aren't a simple fraction of the song's rate, SunVox's samples lie a part of a sample beside ours, and move slowly because of rounding. That can't be heard, but such runs weren't compared sample by sample. Neither were rates above that of the song.
- The two channels get different random numbers, as in SunVox. Ours come from the engine's seed, so that a song always sounds the same.
- With all of the feedback and a constant level in the input, that level adds up without a limit, in both.
