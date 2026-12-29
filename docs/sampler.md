# Sampler

The Sampler is ported from SunVox 1.3b. SunVox has since given it finer envelopes, spline interpolation, 32 voices and more settings. Those are written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box: its library was given settings, instruments and notes, and its output was recorded. Nothing was decompiled, and neither the library nor its output is part of this project, apart from the single figures in `tests/sampler_test.cpp`.

## What was added

- **Interpolation.** "Spline" is a cubic curve through four values (Catmull and Rom).
- **Polyphony.** Up to 32 voices.
- **Tick length.** The length of the envelopes' ticks, where 128 is a tick of the song. They are never shorter than 64 frames at 44100 Hz.
- **Reverse.** Plays the sound from the end of its loop, or from its own end. A change turns the notes that sound around. A sound without a loop ends at its beginning.
- **Attack and release.** Each tick, the attack goes a part of the way to the full level, and the release keeps a part of what is left. Both need the volume envelope. A release of 32768 keeps everything, so that only the envelope and the fade-out end a note.
- **Ignore velocity**, and **exact pitch**, which gives the speed of the sound 16 fractional bits instead of 14.
- **Loops that end with the note.** After the release, the sound goes on to its end.
- **Envelopes with blocks of their own**, for volume, panning and pitch, with any number of points, 32768 levels, a gain, and a velocity influence. The pitch envelope reaches 64 semitones up and down. With "Volume interpolation" it glides in eight steps per tick.
- **A second map** of 128 notes to samples, which counts instead of the one with 96.

## The effect inside

A Sampler can contain another module, such as a Filter, and up to four envelopes that move its controllers. SunVox keeps them in data blocks 0x105 to 0x108 and 0x10A; the last is a whole module file. Seven of the 978 songs and instruments that come with SunVox use this, mostly with a Filter.

- **Place.** The sound of the sample goes through the effect first, and then gets its volume, envelope and panning.
- **One for each note.** Every voice has an effect of its own, which a new note resets. When the note ends, so does its effect: a Delay has no tail.
- **Envelopes.** They have the same ticks, sustain, loop, gain and velocity influence as the others. A level is a share of the controller's whole range, also for switches and lists. With "Volume interpolation" it glides in eight steps per tick, one tick late. If several envelopes move the same controller, the last one counts. A gain that leads beyond 16 bits makes the value begin again at 0.
- **On and off.** If none of the four envelopes is on, SunVox leaves the effect out, and so do we.
- **Odd choices.** A synth as the effect is silent, and a module without sound of its own, such as MultiSynth, changes nothing.

`Module::begin_again()` resets an effect on the audio thread without allocating.

In the interface, the effect is chosen from a list, or loaded from a module file, which can also be another module that changes sound, such as a MetaModule. Its controllers are changed there too. Curves and other data can't be: set the module up in the song, save it as a file and load that. A new effect gets a first envelope that is on but moves nothing, so that it's heard at once; the file then names a controller that doesn't exist. Another type of effect gets new envelopes, because the old ones name controllers by number. The file of the effect is written in our own format, which SunVox can't read.

An instrument of SunVox 1.3b has no place for an effect, a pitch envelope, gain or velocity influence. If one of them is added in the interface, its volume and panning envelopes get blocks of their own, and it is played as in SunVox 2 from then on.

## Recording

The Sampler records the sum of what the modules that are connected to it send. It doesn't pass that sound on. SunVox 1.3b couldn't do this, so it is written from the manual and from measurements like the rest.

- **Record** starts, pauses or stops. A pause leaves the sound out. Patterns, MIDI and the button of the module can change it.
- **Record threshold**, in 1/10000 of the full scale: a recording begins with the first frame that reaches it on either side, or on the left one in mono. After a pause it doesn't count again. Without such a frame, nothing changes.
- **Mono** takes the left side. **Half the sample rate** keeps every second frame, without a filter. **16 bits** only concerns how the sound is stored; otherwise it is stored as float.
- Options start a recording when the song starts, and end it when the song stops.

`Sampler` hands the sound to `modules::SoundOutput`. `engine::SoundRecorder` carries it to the control thread, without locks or allocation, and `Session` puts it into the song when the recording ends: as the first sample, in one step for undo, tuned so that C5 plays it at its own speed. This replaces the module, so its notes end, and so does a recording that has begun in it meanwhile. If the interface doesn't fetch the sound for more than five seconds, some of it is lost, and a message says so. A recording has at most 2^25 values, almost six minutes in stereo at 48000 Hz.

Compared with SunVox 2.1.4d, the number of frames, the first one and the format are the same for five thresholds, the options, pauses, a second recording, and one that a pattern starts and stops. `tests/sampler_recording_test.cpp` holds the figures.

Differences and guesses:

- **Start with the song:** the library did nothing with this option, whether it was set in the song or while it played. We follow the manual. Starting again while the song plays changes nothing.
- A song that was saved with "Record" on doesn't record when it is opened, neither here nor in SunVox.
- With half the sample rate, SunVox counts the frames anew in every block of the sound card. We don't, so the result doesn't depend on its size.
- With 16 bits, SunVox cuts the rest off, and we round.
- SunVox replaces the whole instrument. We keep the other samples, the envelopes and the settings.
- Only the interface stores recordings. Exported songs and the command-line tools play the samples that the song has, and Samplers inside a MetaModule don't record. SunVox's MetaModules weren't tried.
- The Sampler has to be connected to the output, if only through others, because other modules don't run.
- Nobody has recorded with a real microphone yet.

## Instruments of SunVox 1.3b and SunVox 2

SunVox 2 writes "PMAS" into the instrument's block. Without it, and without blocks for envelopes, we play the instrument as 1.3b did, as the reference comparison shows. Otherwise it is played as in SunVox 2, where the following is also different:

- Every voice has its own ticks, which begin with its note. In 1.3b all voices share them, and a new note begins a tick for all.
- Ticks aren't rounded to whole frames.
- A note without a volume envelope fades out within 32 frames when it is released, and a note that takes the voice of another fades over from its last value. Both times are for 44100 Hz.

SunVox 2 plays every instrument in this way. In songs of eleven versions, only one thing was found to depend on the version in which a song was begun: if no voice is free, a new note takes the next one that has been released, but in songs begun before 2.1.3.1 simply the one after the last. Our importer sets the option "Voice order as before 2.1.3" for that, in data block 0x180, which SunVox doesn't have. Instruments of 1.3b always have the old order here.

With four voices, seven tracks and random notes, 24 songs of version 2.1.3.0 and 24 of 2.1.3.1 were rendered by both. All correlate to 0.99 or more.

Instruments made in our interface are new ones, with the envelopes in the instrument's block, which has room for 12 points.

## How it compares

Runs of 14,000 frames with random sounds, loops, envelopes, vibrato, options and settings were compared frame by frame. A run counts as the same if no frame differs by more than 0.0003.

| Runs | Sample rate | Number | The same |
| --- | --- | --- | --- |
| A single note, without a pitch envelope | 44100 | 200 | all |
| Six events, without a pitch envelope | 44100 | 200 | 190 |
| The same | 48000 and 96000 | 200 | 196 |
| The same, with changes of the polyphony | 44100 | 100 | 98 |
| Six events, with a pitch envelope | 44100 | 200 | 192 |

The last row was measured again on other runs, after the rounding of gain, velocity influence and glides was corrected: 192 of 200 were the same, and 198 of 200 with a single note. With "Volume interpolation", a pitch envelope with a high gain turns over at 16 bits, as in SunVox. Two of the runs that still differ have such pitches, many octaves out of range. Most of the others are notes that take over a voice which has just become silent: SunVox fades from an older value there, and we begin at 0. The rest weren't explained.

With an effect inside and random envelopes for it, a run counts as the same within 0.001, because some of them are loud. Runs in which the Sampler alone already differed were left out, except in the rows with one event at 44100 Hz, which were measured again later.

| Effect | Sample rate | Events after the first | Runs | The same |
| --- | --- | --- | --- | --- |
| DC Blocker, EQ, Modulator, Smooth | 44100 | none | 40 each | all |
| Pitch Shifter, Reverb, WaveShaper | 44100 | none | 40 each | 39 each |
| Delay | 44100 | none | 40 | 37 |
| Amplifier, Filter Pro | 44100 | none | 40 each | 36 each |
| Echo | 44100 | none | 40 | 35 |
| Distortion, Filter | 44100 | none | 40 each | 33 each |
| LFO | 44100 | none | 40 | 32 |
| Flanger | 44100 | none | 40 | 23 |
| Vibrato | 44100 | none | 40 | 21 |
| Compressor | 44100 | none | 40 | 17 |
| EQ | 44100 | six | 99 | 95 |
| Filter | 44100 | six | 99 | 82 |
| Amplifier | 44100 | six | 99 | 75 |
| Filter, Amplifier | 48000 | none | 40 each | 35 each |

Of the Amplifier's misses, those looked at were tiny beside a high level. Those of the Flanger had settings that feed back without end, where SunVox gives numbers that aren't valid, and those of the Vibrato were about a frame apart. The Compressor is silent in SunVox, see below. The other misses aren't explained. With a Vocal Filter and random envelopes, the library itself crashes, so that one isn't compared; FFT and Loop weren't tried.

The song "sampler effect envelopes" follows SunVox's level over eight seconds with a correlation of 1.0000.

The comparison needs the SunVox library, so the tests don't repeat it.

## Differences and guesses

- SunVox's Compressor is silent as an effect inside a Sampler. Ours works.
- A MetaModule inside a Sampler can't be reset without allocating, so a new note only stops its sound. Samplers in the song inside it have no effects of their own, so that a small file can't ask for thousands of copies.
- There are as many copies of the effect as the module has voices when it is loaded. A pattern can't raise the polyphony beyond that; a change in the interface replaces the module, which ends its notes.
- Envelopes don't move controllers that need new memory: the unit of a Delay, and the longest times of Loop and Modulator.
- Random numbers in an effect begin again with every note.
- The volume in the instrument's block counts here, as in 1.3b. SunVox 2 ignores it, but it is always 64 in the songs that come with it.
- If an instrument says that it has blocks for its envelopes but none is there, SunVox plays it without envelopes. We take those of the instrument's block.
- A voice that is left out because the polyphony falls stands still, and goes on if the polyphony rises again. SunVox can do something else with such voices.
- A new Sampler has linear interpolation, the default of 1.3b. In SunVox 2 it has the spline.
- The interface shows the levels of the volume and panning envelopes in 64 steps, and those of the others in 1024. It keeps the exact level of every point that isn't changed.
