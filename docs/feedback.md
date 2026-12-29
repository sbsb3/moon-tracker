# Feedback

Links between modules can't form a loop, except through two Feedback modules in a row. Sound takes 20 ms from the first to the second. SunVox 1.3b didn't have this module, so there is no source to port. It is written from the SunVox manual and from what SunVox 2.1.4d does when it is used as a black box, like the [effect modules](effect-modules.md).

## How it works

- **The first** is a Feedback module that gets nothing from another one. It takes the sum of its inputs. Only Feedback modules hear it: for all others, and for the output, it is silent.
- **The second** gets the sound that the first made 20 ms ago (rate / 50 frames, rounded down). It takes only the first Feedback module among its inputs, and no sound from anything else. Other modules can still change its controllers.
- The first can lead to several others. A third in the row gets silence, and so do two that lead to each other. A single one is silent.
- **Volume** goes from 0 to 10000, which leaves the sound as it is. Those of both modules are multiplied. **Channels** set to mono takes the left channel for both.
- Muting or bypassing the first changes nothing. The second is silent then.
- When everything stops, the sound on its way is cleared.

`core::delays_sound()` decides which links are delayed. The engine keeps the sound (`Engine::record_history()`), not the module, and `RenderPlan` ignores these links when it orders the modules. No part of a block is longer than the delay, so the order makes no difference.

The interface connects modules in a loop only if there is such a pair in it. A MetaModule can be made of both or of neither.

## How it compares

Clicks through pairs, loops and the other arrangements above came out of SunVox at the same frames with the same levels, at 44100, 48000 and 96000 Hz for a pair, and at 44100 Hz for the rest. `tests/feedback_test.cpp` holds these results.

The two songs about feedback that come with SunVox, `feedback.sunvox` and `feedback2.sunvox`, are the same to within 0.00001 for as long as they last.

## Differences and guesses

- A change of the first one's volume or channels is heard after 20 ms, because it applies to the sound on its way in. In SunVox, it is heard within a buffer.
- Changes of the volume are smoothed. SunVox's jump.
- What isn't a finite number becomes silence, so that it can't stay in a loop. A loop that amplifies grows up to the engine's limit of 120 dB above full scale.
- Stopping only the first module, with note command 140, clears the sound on its way.
