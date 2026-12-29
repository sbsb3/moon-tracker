# Effect modules

Effects that SunVox 1.3b didn't have, so there is no source to port. They are written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings and test signals, and its output was recorded. The library also reports each controller's name, range and default. Nothing was decompiled, and neither the library nor its output is part of this project.

## How they compare

Each module was given 30,000 frames of noise in one channel and a sine in the other at 44100 Hz, with random settings, and compared sample by sample. Smoothing was off.

| Module | Runs | Largest difference |
| --- | --- | --- |
| Amplifier | 8 | below 1e-6 |
| Compressor | 8, without a side chain | none in 7, 7e-5 in one |
| DC Blocker | 8 | 2e-6 |
| EQ | 8 | none |
| Pitch Shifter | 300 with changes while playing, and 150 of them again at 48000 and 96000 Hz | below 1e-5 in all but six, see below |
| Vibrato | delay measured with a ramp | about a frame |
| WaveShaper | 24, with random curves | 2e-7 without the DC filter, 1e-4 with it |

| Delay, with its later settings | 270 with fixed settings at 44100, 48000 and 96000 Hz, and 170 with changes of all but the times and their unit, at 44100 and 48000 Hz | none |
| Echo, with its later settings | 150 with fixed settings at 44100 Hz, and 150 with changes of all but the length and its unit, at 44100 and 96000 Hz | below 5e-7 |

| Reverb, with its later settings | 180 with fixed settings at 44100 and 96000 Hz, and 240 with changes of all but the mode, at 44100 and 48000 Hz | below 3e-5 |
| Filter, with its later settings, LFO in its own unit | 200 with fixed settings at 44100 Hz, and 80 without the LFO at 96000 Hz | below 1e-6, but one step of the LFO in 2 runs |
| LFO, without the random waves | 300 with fixed settings at 44100 Hz | below 3e-3 in all but 5: see below |
| LFO, without the random waves | 500 with changes of all but the unit and the frequency, at 44100, 48000 and 96000 Hz | below 4e-3 in all but 26: see below |
| Distortion, with its later types, without noise | 400 with fixed settings at 44100, 48000 and 96000 Hz | below 7e-5: see below |
| Distortion, without noise | 150 with changes of all but the frequency, which was 44100, at 44100 Hz | below 7e-5, but one frame each in 4 runs and two in another |
| Loop, with its later settings | 300 with fixed settings at 44100 and 96000 Hz, and 500 with changes of all but the channels and the longest length, at 44100, 48000 and 96000 Hz | none |
| Flanger, with its own unit of frequency | 200 with fixed settings at 44100 Hz, and 260 with changes of all but the unit, at 44100, 48000 and 96000 Hz | none |
| Flanger, with the other units | 210 with fixed settings at 48000 Hz, once a note had started the cycle | none in 163: see below |
| Vocal Filter, with its later settings | 530 with fixed settings at 44100 Hz, 30 of them in songs of 1.3b, and 80 at 48000 and 96000 Hz; 6 with one change each | below 0.3 % of the mean level |
| Smooth | 30 with fixed settings and 30 with changes at 44100 Hz, and 15 with changes at 96000 Hz | below 7e-6, but 2e-5 in one |
| Filter, LFO off | 200 with changes of all but the mode and the LFO's unit, at 44100 Hz | below 3e-6, but one step in 1 run |

The comparison needs the SunVox library, so the tests don't repeat it. `tests/effect_modules_test.cpp` holds single figures from it, `tests/delay_test.cpp` those for Delay and Echo, and `tests/reverb_test.cpp`, `tests/filter_test.cpp`, `tests/lfo_test.cpp`, `tests/distortion_test.cpp`, `tests/loop_test.cpp`, `tests/flanger_test.cpp` and `tests/vocal_filter_test.cpp` those for Reverb, Filter, LFO, Distortion, Loop, Flanger and Vocal Filter.

## The modules

**Amplifier.** Volume, fine volume, gain and balance scale the input; volume times balance is kept in steps of 1/256. Then, in this order: DC offset, bipolar offset (away from zero if positive, towards zero if negative), absolute value, inverse, stereo width. An offset is put out even without input.

**Compressor.** The gain is 1 / (1 + slope × (level / threshold − 1)) above the threshold, and 1 below it. A threshold of 256 is full scale. The level is that of the louder channel, but the RMS is that of both together. In the peak and RMS modes, it is taken over pieces of 1 ms, the sound is delayed by 1 ms, and the gain moves in a straight line across each piece. The third mode looks at each frame, without delay. Attack and release then smooth the gain exponentially, with the setting as the time constant.

**Side chain input** N is the Nth link into the Compressor, counting links that were removed and left a gap. That input controls the gain and isn't heard.

**DC Blocker.** A one-pole high-pass filter at 5 Hz.

**EQ.** The [three band equalizer by Neil C](https://www.musicdsp.org/en/latest/Filters/236-3-band-equaliser.html): four one-pole low-pass filters in a row at 1000 Hz and again at 5000 Hz, and bands that add up to the input of 3 frames ago.

**Pitch Shifter.** Two readers go through the recent sound, R times as fast as it arrives, half a grain (H frames) apart. H is rate × grain size / 2048, rounded down, but at least 4, or 8 from 88200 Hz. The first reader's delay goes from H to 0, or the other way for a lower pitch, and the second one's is H longer. When they reach the end of their way, they start again. The second one's level rises from 0 to 1 while its delay falls from 2H to H, and the first one's is the rest, so that no jump is heard. Without a shift, the sound is only delayed by H.

- R comes from a table with 64 steps to a semitone, rounded down to 1/32768. The readers' levels have steps of 1/32768 too. The "LQ" modes take the earlier of two frames, the others interpolate.
- The output, before the volume, times feedback / 256 is added to the sound that the readers find.
- With "Bypass", and without a shift or feedback, the module fades to its unchanged input within one second (slow) or a quarter of one (fast), and back when that ends. The volume doesn't apply to the unchanged part. A shift that rounds to nothing after the scale counts as none.
- A note sets the pitch so that the sound moves by the distance from C5, whatever the scale is: the pitch is divided by it. That can lead beyond the controller's range, where the controller stops, but not the sound.

**Smooth.** Each channel has a level that follows the input. In the linear mode, it rises by at most rise / rate in a frame, and falls by at most fall / rate. As a low-pass filter, it takes the share 1 − exp(−2π × frequency / rate) of the distance to the input, with the rise as the frequency on the way up and the fall on the way down. The scale multiplies both; "Fall = Rise" uses the rise for both. At 0, the level stands still. Its settings aren't smoothed, since a jump in them makes none in the sound.

**Vibrato.** A delay with linear interpolation. It lasts D × (1 + sin(2π × phase)), where D is 20 ms × amplitude / 256, and the amplitude is first squared (/ 256) if it is exponential. The frequency units are the first seven of the LFO. A note and "Set phase" restart the cycle.

**WaveShaper.** The curve has 256 points, which SunVox stores as 16 bit numbers in data block 0. In the order of the signal: input volume, curve, mix with the unchanged input, output volume, and then the DC Blocker's filter, if it is on.

With "Symmetric", a sample of x is looked up at 256 × |x|, gets half the curve's height and keeps its sign. Without it, x is looked up at 128 × (x + 1), and the curve covers the whole height. The two "HQ" modes interpolate between points and stop one step of a 16 bit number short of the last one. The two "LQ" modes treat x as a 16 bit number, so that rounding goes towards zero, and take a single point; with "Symmetric", a zero then counts as negative.

A new WaveShaper has a straight curve, which only limits the loudest parts.

**Delay** and **Echo** come from the archive, but got more settings later:

- **Units.** A time is a number of parts of a second (16384 for the Delay, 256 for the Echo), milliseconds, ticks, lines, halves or thirds of a line, or the period of a frequency, where 0 counts as 1 Hz. The Delay also has parts of 1/44100 and 1/48000 of a second and frames. The result is rounded down, and is at least a frame. Ticks and lines follow the tempo at once. An Echo lasts at most 4 seconds.
- **Ranges.** Automation reaches 256, but 4000 with milliseconds, 8192 with a frequency, and 32768 with the three smallest units of the Delay. The Vibrato's frequency has 2048, 4000 with milliseconds and 16384 with a frequency. Another unit leaves the number as it is. Files can go beyond the range; we take up to 32768 for a time.
- **Delay multiplier.** Multiplies the time after it was rounded. A Delay lasts at most a minute.
- **Feedback of the Delay.** With x the input, d the frame that is one delay old, with its sign changed by "Inverse", and g the feedback, negative if so chosen: the memory takes in m = x + g × d. The all-pass filter puts out d − g × m instead of d. Wet and the volumes come after that.
- **Right channel offset of the Echo.** The right channel's sound waits for that part of the length before its first echo. All of it is the same as none.
- **Filter of the Echo.** A one-pole low-pass filter with the factor 1 − exp(−2π × frequency / rate), or what it takes away. It acts on every echo, also on the feedback.

Some times of the Delay differ by a frame from SunVox 1.3b, also in old songs: 0 lasts one frame instead of none, and at 44100 Hz, 94, 107, 175, 188, 201, 214, 227 and 256 parts of a second are a frame longer, because 1.3b rounded twice. The Delay also takes notes; see [event-modules.md](event-modules.md).

**Reverb** and **Filter** are from the archive too, with later settings.

**Reverb:**

- **Room size.** Scales the length of all its delays, with 16 as the size of 1.3b; 0 counts as 1. The result is rounded down once, after the sample rate.
- **Random seed.** 0 keeps the lengths of 1.3b. Any other seed gives each delay half of its length plus r modulo the length, and the right channel 23 frames more, as before. The numbers r come from the generator that the C standard has as its example, which the archive uses too: first for the combs of the left channel, then those of the right one, then the all-pass filters in the same order.
- **Changes.** A new size or seed leaves the sound in the delays where it is. A delay that is beyond its new end begins again.
- **All-pass filter.** "On" is that of 1.3b, which isn't a true all-pass filter. "Improved" is one, and "off" leaves it out. Both of these are four times as loud.
- **Width.** Below 256, SunVox 2 mixes the new left channel into the right one, where 1.3b took the old one, so the two sides aren't alike. We follow SunVox 2.

**Filter:**

- **Start.** A song begins with the stored volume, frequency and resonance, and without a stored impulse. 1.3b moved there from its defaults. SunVox 2 starts this way in songs of older versions too.
- **Closed.** Below about 17 Hz at 44100 Hz, nothing passes any more. The low-pass and band-pass filters then fade what they last put out, by 1/256 in each frame at any sample rate. The high-pass and notch filters hold it, as all of them did in 1.3b.
- **Exponential frequency.** The frequency is squared and divided by 14000.
- **Roll-off.** One to four filters in a row. Only the last one has the resonance.
- **LFO.** That of the [Filter Pro](filter-pro.md), with the same units, waveforms and clock. It adds up to 7000 Hz × amplitude / 256 either way, after the exponential scale, and the frequency that it swings around is moved to keep the whole swing between 0 and 14000 Hz. A note and "Set LFO phase" restart it.
- **Response.** The LFO goes through it as well. All settings move at the LFO's steps, so with a frequency in ms or Hz they move five times as fast, even if the LFO's amplitude is 0. In 1.3b, a rising volume ignored the response; since SunVox 2 it doesn't.
- **Mix.** The volume times the mix isn't rounded any more.

**LFO.** This one isn't ported from the archive any more. SunVox 2 computes its waves in another way, and the 8 bit table of 1.3b is up to 0.006 off, so it is written from measurements as a whole.

- **Level.** With w as the height of the wave, from 0 to 1, the sound is multiplied by volume × (1 − amplitude × (1 − w)). As a generator, the module puts out that number itself.
- **Waves**, with x as the place in the cycle, from 0 to 1. Sine: (1 − cos 2πx) / 2, so that a cycle starts at its quietest. Square: 0 up to the duty cycle, then 1; the duty cycle counts as at least 1 and at most 254 of 256. Saw: x. Falling saw: 1 − x. Triangle: |1 − 2x|. Random: another number in each cycle. Smooth random: a straight line from one number to the next. Both stay at 0 for the first cycle.
- **Sine quality.** Low takes one of 512 steps of a table with 16 bits, middle goes in a straight line between them, and high and auto compute the sine.
- **Panning.** The right channel has 1 − w. Only the first of the two sines, which old songs have, is a quarter of a cycle ahead there instead. In mono, the type doesn't matter.
- **Smooth transitions.** After every jump, a wave goes from the old level to the new one within 1/256 of a cycle.
- **Units.** 1/64 Hz, milliseconds, Hz, ticks, lines, halves and thirds of a line, semitones and hundredths of a semitone; note 0 has 16.334 Hz. Transpose, finetune and the scale then change the frequency, which stays below half the sample rate.
- **Clock.** Goes on without a volume, where 1.3b stood still. A note and "Set phase" restart it; automation of "Set phase" has 512 steps.
- **Range of the frequency.** Automation reaches 256, but 4000 with milliseconds, 16384 with Hz and 25600 with hundredths of a semitone. In songs that were begun with a version before 1.9.2.2 it goes from 1 to 2048 in every unit. SunVox looks at the version of the song for that; our importer sets an option of the module, "Frequency from 1 to 2048", in a data block that SunVox doesn't have.

Most of the difference is that SunVox rounds the quiet part of a square down to 1/256 of the full level, which we don't. In the runs above the limit, SunVox's right channel is silent for the rest of an audio buffer after a mono mode ends, which isn't copied, or an edge falls one frame earlier or later, or the unit is one of the last two, where frequencies between semitones or high ones differ by less than a millionth.

**Distortion** is from the archive, with nine more types, noise and another clock. The signal goes through the bit depth, the lower rate, the type, the volume and the noise, in this order.

- **Types with a limit.** The limit is L = 1 − power / 256, but at least 1/256, and the result is divided by L. "Limit" and "fold" are those of 1.3b: the second one folds once and cuts off what is left. "Signed triangle fold" folds as often as needed, between −L and L. "Triangle fold" does the same, but gives the result the sign of the input. "Overflow" jumps from L to −L and the other way, as a 16 bit number does. "Fold and overflow" folds what is below −L up once, and then lets it overflow.
- **Types without a limit.** The input x is mixed with a curve, of which power / 256 is the share. Cubic: 1.5x − 0.5x³, with x cut off at ±2. Sine: sin x. Fourth power: 1 − (1 − |x|)⁴, and 1 from |x| = 1 on. Root: x / √(x² + ¼). Ratio: x / (|x| + ¼). The last three keep the sign.
- **Frequency.** A new sample is held after exactly rate / frequency frames, where 1.3b rounded that to 1/256 of a frame, so the two hold other samples. 0 counts as 1 Hz. Another frequency keeps the place in the cycle, and 44100 stops the clock. The first sample is held at once.
- **Noise.** Each frame y becomes y × (1 + r × noise / 256), where r is evenly spread from −1 to 1 and differs between the channels. Silence stays silent.

SunVox gives the types names only in a picture; ours describe what they do. The difference in the first two types is that they reach 32767/32768, as in 1.3b, where SunVox 2 reaches 1. That in "overflow" is that SunVox rounds down to 16 bits. The single frames lie exactly on a jump of "overflow" or its relatives, where rounding decides.

The runs with a fixed frequency used ones whose cycle never ends exactly on a frame. Where it does, SunVox's sum decides by its rounding, and can hold the sample one frame later than ours. After a change of the frequency, that also happened elsewhere: in 44 of 250 runs, some samples were held a frame apart.

**Loop** is from the archive, with more settings and another way back to recording.

- **Length.** In 1/128 of a line, lines, halves or thirds of a line, ticks, milliseconds, or as a frequency, where 0 counts as 1 Hz. The result is rounded down once, is at least a frame, and at most the "longest length" in seconds. It counts at once: a position behind the new end goes back by whole lengths.
- **Repeats.** 128 never end.
- **Fades.** A repeat begins with a fade from the last frame of the piece, which lasts 1 ms, but at most half the length. SunVox 2 also fades from the last repeat into the next recording, which 1.3b didn't.
- **Ping-pong.** Every other repeat runs backward, beginning with the first one. There is no fade where the direction changes, only into the recording.
- **Waiting.** A recording only begins once there is sound, and doesn't wait again before its end.
- **Notes.** A note begins a new recording, as every change of the repeats does, or with the other setting only the current repeat.
- **Range of the length.** Automation reaches 256 with the first unit and 8192 with the others. In songs that were begun with a version before 2.1.0.0 it is 256 in every unit; our importer sets the option "Length up to 256" for them.

**Flanger** is from the archive too.

- **Delay.** Moves as in 1.3b, but SunVox 2 reads it between two frames instead of taking the nearest ones. It is rounded down to 1/32 of a unit, of which the longest delay has 1024. It begins at its setting, not at the longest one.
- **Units of the vibrato's frequency.** Those of the Filter, but its own one is 200 / 4096 Hz. The vibrato moves in 200 steps a second, or in 1000 with milliseconds and Hz.
- **Start.** The cycle begins at "Set vibrato phase", also with a note. In songs that were begun with a version before 1.9.3.0 it begins at 0 until a note or a change; our importer sets the option "Vibrato starts at phase 0" for them.

In the runs with other units that differ, steps of the vibrato fall a frame earlier or later, or the table of the sine is read one place further where the cycle lies on the edge between two. At 44100 Hz, about a third of the steps with milliseconds and Hz are a frame apart, because SunVox's clock runs from when the module was made.

**Vocal Filter** is from the archive as well.

- **Vowel 1 to 5.** The vowels that the setting "Vowel" goes through, in this order.
- **Random frequency.** Moves every formant by (r − 16384) × setting / 4096 Hz, which is up to 4096 Hz either way. A result below 100 Hz or above 8000 Hz is mirrored there. Between two vowels, the moved frequencies are blended.
- **Random seed.** r is the first number, from 0 to 32767, of the generator that the archive uses, for a seed of (random seed + character) × 32768 + 15 × vowel + formant, all counted from 0. So another character with a lower seed gives the same numbers.

**Mono**, where a module has it, takes the left channel for both.

## Guesses

- When the time of an Echo changes while it plays, what is on its way comes out differently than in SunVox, which can then be silent for a while. Ours works as in the archive.
- When a Delay needs more memory than before, for example because the tempo falls, part of the sound on its way is lost, though not the same part as in SunVox.
- The memory of a Delay depends on its unit, so changing that in the interface replaces the module. If a pattern changes the unit, times can stop short of a minute.
- Where "Mono" is on in a WaveShaper, the unchanged input in the mix is that of the left channel too.
- That its "side chain" counts gaps was seen with one removed link. Whether a bypassed Compressor should pass its side chain on: we pass on everything that comes in.
- A link that is left out because it closes a loop can't be a side chain.
- Where the Vibrato's cycle is after a reset: at the value of "Set phase". While playing, SunVox's cycles start where they are.
- Controllers that change the sound at once are smoothed, as elsewhere in our engine.
- After an extreme note with a small pitch scale, a Pitch Shifter whose scale then grows would have to move the sound by more than 16 octaves. Our pitch stops there and SunVox's does something else. The six runs that differ are of this kind.
- In the mono modes, a Pitch Shifter keeps taking in the right channel. SunVox doesn't, so the right one starts with silence when such a mode ends.
- Stopping a song puts the readers of a Pitch Shifter back to their start.
- At sample rates below 30,000 Hz, the EQ's upper crossover moves down, so that its filters stay stable.
- When a Reverb or a Filter leaves a mono mode, SunVox's right channel is wrong until its next audio buffer, which isn't copied.
- With an LFO in ms or Hz, some of the Filter's steps fall at other frames than in SunVox, as in the Filter Pro. In the units of the song's tempo, 22 of 32 runs were the same once the clocks began together, and the others differed in single steps. SunVox's clock runs from when the module was made.
- The random waveforms of the Filter and the LFO have their own numbers, and so does the noise of the Distortion.
- The clock of a Distortion goes on at volume 0, where that of SunVox stands still.
- When a Distortion starts to hold samples, SunVox's right channel first holds the left one's, which isn't copied.
- What counts as sound for a Loop that waits: ours begins with the first frame that isn't 0. SunVox begins with the piece of its audio buffer in which another module starts to play, so a sound that begins with a few zeros can be recorded some frames earlier there. The Input module always counts as sound in SunVox.
- When a Loop leaves mono, SunVox's right channel has nothing recorded, which isn't copied.
- A new unit of the Flanger's vibrato keeps the place in the cycle. SunVox's jumps to another one.
- Volume and amplitude of an LFO are smoothed, also in its generator mode.
- A new Filter, Reverb, LFO or Flanger has the defaults of 1.3b: a response of 256, a wet level of 64, the first sine and a response of 10. In SunVox 2 they are 8, 40, the second sine and 2.
