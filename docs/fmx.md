# FMX

SunVox 1.3b didn't have this module, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings, notes and input, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project, apart from the single figures in `tests/fmx_test.cpp`.

## What it does

Up to 32 voices have five operators each. An operator plays a waveform with its own envelope, and changes the operators with higher numbers, the output, or both. Operator 5 always goes to the output.

- **Pitch.** The step of a phase follows the note, as in the Generator, times "Freq multiply". A constant pitch replaces the note. 8192 turns it off, and 64 units are a semitone.
- **Waveforms** have 256 points, joined by straight lines. The custom one is data block 0: 256 floating-point numbers. Without the block, it is silent. Its editor is below the controllers.
- **Modulation type** says what an operator makes of the sum of those that lead to it: an offset of its phase, a factor of its frequency or its volume, a sum, a difference, the smaller or larger value, a bitwise AND or XOR of 16-bit values, or the value closer to or further from zero.
- **Feedback** is an operator's last value, before its envelope. It acts only with the types phase, frequency and phase+. **Self-modulation** adds the waveform to its own phase, by up to 8 cycles. With phase+, both are taken after the envelope.
- **Gain.** Volume and velocity, then the scaling per key, then the envelope gain, each rounded down. The scalings follow curves whose steepness doubles every 16 steps of the setting. The scaling of the envelope shortens its times.
- **Envelopes** are those of the [ADSR](adsr.md), whose code they share.
- **Voices.** A new note takes the next voice in turn. If all are busy, it takes the next one that has been released, if there is one. In songs begun before version 2.1.3.1 it doesn't, for which our importer sets an option in data block 1, which SunVox doesn't have. A voice ends when all operators that lead straight to the output have ended. If a voice is taken over while it sounds, its last value fades out within 0.7 ms, but only if an operator that can be heard has an attack.
- **Panning** and the operators' gains glide. A note's own panning is added to that of the module. In mono, both sides get the gain of the left one.
- **Sample rate.** Below the output's rate, the voices are computed at the chosen one and joined by a cubic curve.
- **Noise** is added to the waveform. "Noise filter" isn't a filter in SunVox: it sets how many random points there are, (value / 32768)² × 44100 per second, with a cubic curve through them.
- **Input.** The left channel can modulate any operator. It can also become the custom waveform: 20 ms of it are taken, and the second half fades into the first, so that the cycle has no step at its end. "Continuous" does this again and again.

## How it compares

Random settings and 5 to 7 events were played for 8000 frames each and compared frame by frame. The events were notes, note offs and changes of settings.

| What was random | Events | Sample rate | Runs | Different |
| --- | --- | --- | --- | --- |
| All settings of the operators but noise, and input; no smoothing | 6 notes and note offs | 44100 | 50 | none |
| The same with smoothing | 7 notes and note offs | 44100 | 50 | 4 |
| | 6 | 48000 | 50 | 2 |
| | 5 | 96000 | 80 | 2 |
| Settings that change during a note; no smoothing or envelopes | 5 changes | 44100 | 50 | 2 |

"Different" means by more than 0.0003 in some frame, or 0.0001 without smoothing. Two of the cases were reduced to a few settings: an operator with phase+, strong feedback and strong self-modulation, whose sound is so sensitive that the last digits grow into differences. Others are single frames in which SunVox applies the volume to a whole buffer, as the ADSR does. The rest weren't looked at.

The noise has the same spectrum to within 1.5 dB at three settings of its filter, wherever it is above -40 dB. With other values of `VERS` and `BVER`, SunVox only chose other voices when all were busy.

Seven of SunVox's example songs use the module. Six were compared by level over their first eight seconds: five have a correlation above 0.99, and one 0.92. That one also needs the FFT, which was missing then; with it, the correlation is the same. The seventh, by So_ingMachine, begins its notes at random phases and moves them with a random LFO, so SunVox doesn't play it the same twice either; see the open questions in [ROADMAP.md](../ROADMAP.md).

The comparison needs the SunVox library, so the tests don't repeat it.

## Differences and guesses

- With a lower sample rate, a note always sounds two frames of that rate later than at full rate. In SunVox, only the first one after a pause does, and later ones begin at once.
- SunVox takes a captured waveform into use at the edge of one of its buffers. Ours counts from the frame after its last one.
- If smooth transitions are turned on after the volume has changed, SunVox's volume begins at the one it had when they were last on. Ours begins at the one that is heard.
- Values of the custom waveform beyond ±16, or that aren't numbers, count as 0.
- The random numbers are our own, and each voice has its own generator.

## Known limits

- With default settings, eight voices take 1.3 % of one core at 48000 Hz, more than any other synth: `tracker_bench` measures 0.2 % for FM.
- A waveform that was captured from the input isn't saved with the song.
- There is no picture of how the operators are connected. That of the envelopes leaves out the scaling per key.
