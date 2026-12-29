# Pitch Detector

The Pitch Detector listens to the left channel of its input, and sends the pitch that it hears as a note to the modules that it is linked to. SunVox 1.3b didn't have it, so there is no source to port: it is written from the manual and from the notes that the SunVox 2.1.4d library sends when it is used as a black box. For that, its notes went through a Pitch2Ctl and a Velocity2Ctl into Amplifiers, so that pitch and velocity could be read from the sound at every frame.

## The note

- It has a single note. Another pitch moves the note that sounds, even by an octave, and doesn't start a new one.
- **Velocity** is the level × 256 × (1 + gain), rounded down, and at most 256. The level is the peak of the last period for the zero crossings, and the root of the mean square of the buffer for the others.
- **Threshold.** The note ends when that level is below the threshold / 10000. As long as it isn't, the note goes on, even if no pitch is found.
- **Finetune** is added to the pitch before "Microtones", when it is off, rounds it to the nearest semitone.
- **Low-pass filter.** One to four state variable filters in a row (Chamberlin), of 12 dB each, with a damping of 1.5. So each has 2/3 of the level at its frequency. The step is 2 sin(π × frequency / rate).

## The algorithms

- **Zero crossing.** A period lasts from one crossing upward to the next, with a straight line between the two frames around it. The note begins with the second crossing, and ends 1/25 of a second after the last one.
- **Autocorrelation.** This is YIN by de Cheveigné and Kawahara (J. Acoust. Soc. Am. 111, 2002): the first half of the buffer is compared with what comes up to half a buffer later. "Autocorrelation threshold" is the absolute threshold of that paper. So the lowest note has two periods in the buffer.
- **Cepstrum.** The transform of log(|X|² + 0.1), where X is that of the buffer with a Hann window. The highest point between a shortest period and half the buffer counts. The shortest is 1/1000 of a second, or 1/2000 with an analysis rate of 44100 Hz. If the curve only falls from there, there is no pitch.
- **Spectrum.** The strongest partial, which needn't be the lowest one: the highest point of the spectrum with a Gaussian window, whose standard deviation is an eighth of the buffer. SunVox has this algorithm as number 3, but its manual doesn't mention it.

The last three take the top of a parabola through the three points around the one that they find.

**Buffer.** The analysis rate is 12000, 24000 or 44100 Hz, whatever the rate of the song is. The buffer has 64, 128, 256, 512 or 1024 samples at 12000 Hz, twice as many at 24000 Hz, and four times as many at 44100 Hz. An overlap of 0 to 100 % says how many of them were in the last analysis too. There are at least 8 new ones.

## How it compares

Saws, squares, sines and sums of harmonics, some with a little noise, went through both with random settings; the frequency and the wave were random too, and the frequency changed once. This is the share of the time in which both sent the same pitch to within a tenth of a semitone, in 400 runs at 44100, 48000 and 96000 Hz:

| Algorithm | Same pitch |
| --- | --- |
| Zero crossing | 100 % |
| Autocorrelation | 96 % |
| Cepstrum | 66 % |
| Spectrum | 83 % |

With an analysis rate of 44100 Hz at that rate, where both look at the same samples, single analyses were compared too: all of 312 for the spectrum were the same to within 0.02 semitones, and 94 % of those for the cepstrum to within 0.05. The autocorrelation is the same to 1/256 semitone without noise, and to about a cent with it.

The rest has these reasons:

- At 12000 and 24000 Hz, SunVox's analyses begin at other frames, which depend on the size of its audio buffer. After a change, and for notes with few periods in the buffer, that makes a difference.
- A sine has no harmonics, so its cepstrum has no clear peak, and small differences decide.

`tests/pitch_detector_test.cpp` holds single figures from SunVox. The comparison itself needs its library, so the tests don't repeat it.

## Differences and guesses

- SunVox takes the level of the cepstrum and the spectrum from every second sample, and that of the autocorrelation partly so. Ours takes all of them.
- With a large buffer, SunVox analyses as often as the overlap says. Ours does so at most 32 times per buffer, to limit the work, so from 97 % on more overlap can change nothing.
- The step to a lower rate uses a cubic curve without a filter before it. In SunVox high tones come through as well, but the exact curve wasn't measured. The low-pass filter of the module is there for them.
- Another algorithm ends the note. Another rate or buffer forgets the sound so far, but the note goes on. What SunVox does wasn't tried.
- "Record notes" does nothing yet, as in Ctl2Note.
- The interface doesn't show the pitch that was found.
