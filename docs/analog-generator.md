# Analog Generator

SunVox 1.3b didn't have this synth, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings and notes, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project.

## What it does

Each note has two oscillators and white noise, then a filter, then a volume envelope.

**Waveforms.** Triangle and saw go through two cycles for each cycle of the others, so they sound an octave above them. Triangle, saw, square, drawn and sampled noise give each frame the average of the waveform over it, which keeps aliasing down. The duty cycle only changes the square wave, whose average stays at zero. The drawn waveform is 32 signed bytes in data block 0, with or without a spline through them. The same bytes give the harmonics waveform: harmonic n has the fourth power of byte n / 128, with its sign.

**Envelopes.** A setting `a` of attack or release changes the level by k² / 32768 per frame at 44100 Hz, where k is 22 − a / 4 up to 64 and 8 − a / 32 above. The smallest change is 1/32 / 32768. The exponential envelope is the square of the level.

**Filter.** A state variable filter that runs twice for each frame, with f = π × frequency / sample rate and damping (1536 − resonance) / 1024. In the 24 dB types a second one follows, without resonance. Its own envelope is linear, has the same speeds and moves every 64 frames. The exponential frequency is F² / 14000.

**High notes** fade out: by 1/256 less for every note up to the 81st, then by about 7.9/256 per semitone, to silence about 32 semitones higher.

**Controllers of single notes.** A note's volume multiplies the module's, and its panning is added to it. A waveform, duty cycle, filter type, frequency or resonance of its own takes the place of the module's until the note ends.

**Voices.** If no voice is free, a note takes the next one that has been released, or else the one after the last. In songs begun before version 2.1.3.1, SunVox doesn't look for released ones. Our importer sets an option for that, in data block 2, which SunVox doesn't have.

**Options** are bytes of data block 1: byte n is the option with the controller number 0x7F − n.

## How it compares

Single notes were compared sample by sample at 44100 Hz, over 4096 frames from note C4.

| Settings | Largest difference |
| --- | --- |
| Sine, triangle, envelopes, panning, drawn waveforms | below 0.002, or 0.01 with a spline |
| Saw and square | 0.05 at single steps, below 0.003 on average |
| Filters with fixed settings, peaks up to 2 | below 0.022 |
| Filter envelope | below 0.04 |
| Second oscillator | below 0.025 |
| Filter frequency = note frequency, strong resonance | up to 1.4 of a peak of 9 |

The whole output of five of SunVox's example songs was also compared by level. Three are within 5 % in every tenth of a second, one has a single tenth that differs more, and one needs a module that we don't have.

The comparison needs the SunVox library, so the tests don't repeat it. `tests/analog_generator_test.cpp` holds single figures from it.

## Differences and guesses

- Frequencies are exact. SunVox's low notes are up to 0.6 % flat, so "increased accuracy" changes nothing here.
- With "filter frequency = note frequency", SunVox's cutoff is up to 1 % lower than ours.
- LQ modes sound like HQ.
- The noise waveforms are random in SunVox too, so only their level and spectrum can match. The coloured ones are our own filters; blue is within 2 dB of SunVox's spectrum, grey within 3 dB, and the others closer.
- "Smooth frequency change" glides over one tick. SunVox's speed wasn't measured.
- "Retain phase" keeps the phase that the voice stopped at.
- True zero applies to the volume envelope, not to the filter's.
- A closed low-pass or band-pass filter fades by 1/256 per frame, at every sample rate.
- A filter's frequency is limited below the point where it becomes unstable, which matters at sample rates below 44100 Hz.
- Changes of the duty cycle, noise and second oscillator aren't smoothed, and can click.
