# Input

The Input module plays sound from outside the song, such as that of a microphone. SunVox 1.3b didn't have it, so there is no source to port: it is written from the manual and from what the SunVox 2.1.4d library does when it is used as a black box.

## What it does

- **Volume** runs from 0 to 1024, where 256 leaves the sound as it is.
- **Channels:** mono, the default, takes the left channel for both sides. Stereo takes both.
- It adds no delay and doesn't limit the sound. Notes don't concern it, and it can't get sound from other modules.
- Inside a MetaModule it is silent, as in SunVox, and the song's issues say so.
- An exported song has no sound from outside.

## How the sound arrives

`Player::hear()` takes a block of recorded sound for the next `render()`. The engine hands it to the modules as `ProcessArgs::outside`. `AudioDevice` records and plays with one device in duplex mode, so both have the same clock.

The interface records only if the user has chosen a sound input in the settings and the song has an Input module. None is chosen at first, so that a song from somebody else can't turn on a microphone. If the input can't be opened, the song plays without it, and the status of the sound says so. `tracker_play` listens with `--listen` or `--input NAME`.

## How it compares

The levels for five volumes, in mono and stereo, are the same as SunVox's; `tests/input_test.cpp` holds them. So is the place of a single frame.

## Differences and guesses

- Changes of the volume are smoothed. SunVox's jump.
- What isn't a finite number becomes silence, whatever a driver delivers.
- That SunVox is silent inside a MetaModule was only tried with the library, not with its interface.
- While a song inside a MetaModule is open for editing, it plays alone, and its Input modules can be heard.
- Nobody has tried this with a real microphone yet, only with simulated devices.
