# ADSR

SunVox 1.3b didn't have this module, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box, as the [effects](effect-modules.md) were.

## The envelope

Attack, decay and release last N = rate × time / 1000 frames, rounded down. Each has a phase of 30 bits, to which every frame adds 2^30 / N, also rounded down, before it is used. The curves work on the upper 15 bits, x from 0 to 32768:

| Number | Curve | Height at x, as a share |
| --- | --- | --- |
| 0 | linear | x |
| 1, 2 | square, fourth power | x², x⁴ |
| 3, 4 | the same, mirrored | 1 − (1 − x)², 1 − (1 − x)⁴ |
| 5 | cosine | (1 − cos πx) / 2 |
| 6 | at once | 1, except at 0 |
| 7 | almost at once | 32x, at most 1 |
| 8 to 11 | 2, 4, 8 and 16 steps | x, rounded down to a step |

The names are ours. Decay and release go through their curves backwards: the decay from the top to the sustain level, the release from 1 to 0.

- **The release is a factor.** It lowers what attack and decay give, and these go on meanwhile. A note that is let go early therefore still rises for a while.
- **Sustain.** "On" holds the level until the envelope is stopped. "Off" goes from the decay straight to the release, and "repeat" starts again after that until it is stopped.
- **Length 0.** An attack of 0 takes no frame, a decay of 0 two frames, and a release of 0 one.
- **Changes** of times, levels and curves act at once, in the middle of a stage too.

## Starting and stopping

- "On NoteON" and "On NoteOFF" count the tracks that hold a note. A note that follows another one on its track replaces it, and the end of the old one is ignored. Velocity and pitch don't matter.
- "State" shows whether the envelope was started. Setting it to "start" does nothing while a started envelope sounds. After an envelope without sustain has ended, it starts another one, though "State" was "start" all the time.
- With the pedal, a stop waits until the pedal is let go.
- If "State" is "start" in a file, the envelope starts when the song is loaded.
- "All notes off" stops it, unless "On NoteOFF" is "do nothing".

## Smooth transitions

- **Restart** (1): the level before the restart is added to the new attack, and falls by twice the attack's speed, in a straight line. With steep curves the sum can go above 1.
- **Restart, smoother** (2): the attack begins at the place where its curve has the level of before.
- **Volume** (1 to 3): two one-pole low-pass filters at 100 Hz, one after the other. When an envelope begins from silence or repeats, the volume jumps to its setting.

## Output

As a generator, both channels have the envelope × volume. As a modulator, that is multiplied with the input. The mono mode takes the left channel for both.

## How it compares

20,000 frames each, with random settings, notes, and changes of controllers while it plays, sample by sample:

| Runs | Result |
| --- | --- |
| 420 at 44100 Hz, 150 at 48000 Hz and 150 at 96000 Hz, without changes of the volume | no difference |
| 400 at 44100 Hz, with changes of the volume | below 4e-5 in all but 13, see below |
| the ADSRs of four songs that come with SunVox, alone, for six seconds | no difference, apart from a shift of one frame in the whole song |

The comparison needs the SunVox library, so the tests don't repeat it. `tests/adsr_test.cpp` holds single figures from it.

## Differences and guesses

- SunVox applies the volume to a whole buffer at a time, so a volume that moves jumps to its setting where the envelope ends or restarts within the buffer. A soft restart can get lost in the same way. Ours doesn't depend on the buffer.
- After a pause, SunVox leaves the right channel of the stereo modulator silent for one buffer. Ours doesn't.
- If smooth transitions are turned on after the volume has changed, SunVox's volume begins at the one it had when they were last on. Ours begins at the one that is heard.
- After "stop all notes and synths" or "stop module", SunVox's envelope is silent until something starts it. Ours starts again if it was "State" that started it, because our engine sends the same event when a song begins to play, and a song should always begin in the same way.
- At most 256 notes are counted.
