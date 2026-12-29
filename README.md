# Modular tracker (name to be decided)

An open-source modular synthesizer and pattern tracker inspired by SunVox, written in C++20. It is an independent project and is not endorsed by SunVox's author.

![The tracker's interface: pattern editor, controllers, modules and timeline](tracker.png)

It's at an early stage. `tracker_app` is the tracker itself: a pattern editor, a timeline, a view of the connected modules, their controllers with a simple sample editor, and WAV export, also of single modules. Everything can be done with the keyboard; the settings list the shortcuts and can change them, and `Ctrl+F1` opens the help.

To start, press the keys `Z` to `M` and `Q` to `P` to write notes, `F10` to play and `F12` to stop. `Space` turns writing off and on. `Alt+1` to `Alt+4` go to the pattern, the controllers, the modules and the timeline. `Alt+M` or a click on the button at the upper left opens the main menu, and a right click the menu of a panel. The shortcuts follow those of SunVox; the settings offer a second set.

There are also five command-line tools:

- `tracker_dump` prints what a `.sunvox` or `.sunsynth` file, a project, or a module in our own format contains.
- `tracker_convert` saves a `.sunvox` song, a MIDI file or an [XM or MOD file](docs/xm-files.md) in the project's [own format](docs/project-format.md), or any song [as a MIDI file](docs/midi-files.md).
- `tracker_render` renders a `.sunvox` song or a project to a WAV file. It plays the 14 modules of SunVox 1.3b: Generator, Kicker, FM, Sampler, SpectraVoice, Delay, Echo, Loop, LFO, Distortion, Flanger, Filter, Vocal Filter and Reverb. Of the later ones it plays MetaModule, the seven that send events, ADSR, Analog Generator, Amplifier, Compressor, DC Blocker, EQ, Feedback, FFT, Filter Pro, FMX, Input, Modulator, Pitch Detector, Pitch Shifter, Smooth, Vibrato, Vorbis player, WaveShaper and DrumSynth. It says which others are missing.
- `tracker_play` plays a song in real time. Instruments can be played, and controllers changed, from MIDI devices. With `--listen`, Input modules play what the sound input gets. `tracker_play --list` shows the audio and MIDI devices.
- `tracker_bench` measures how much processor time each module needs.

[docs/pattern-effects.md](docs/pattern-effects.md) lists the pattern effects, [docs/event-modules.md](docs/event-modules.md) describes the modules that send events, [docs/metamodule.md](docs/metamodule.md) the module that contains a song, [docs/effect-modules.md](docs/effect-modules.md) the newer effects, [docs/pitch-detector.md](docs/pitch-detector.md) the Pitch Detector, [docs/fft.md](docs/fft.md) the FFT, [docs/kicker.md](docs/kicker.md) and [docs/fm.md](docs/fm.md) what changed in the Kicker and the FM, [docs/spectravoice.md](docs/spectravoice.md) the later harmonics of the SpectraVoice, [docs/generator.md](docs/generator.md) and [docs/analog-generator.md](docs/analog-generator.md) the Generator and the Analog Generator, [docs/adsr.md](docs/adsr.md) the ADSR, [docs/feedback.md](docs/feedback.md) loops between modules, [docs/supertracks.md](docs/supertracks.md) patterns that share their tracks, and [ROADMAP.md](ROADMAP.md) has the plan.

## Build and test

You need CMake 3.25 or later, a C++20 compiler and Git. The first configure downloads doctest, dr_mp3, miniaudio, RtMidi, Dear ImGui and SDL. `-DTRACKER_BUILD_APP=OFF` leaves out the interface with the last two, and `-DTRACKER_BUILD_IO=OFF` everything that needs a window, sound card or MIDI port. On Linux, install the headers for MIDI and windows first; on Debian and Ubuntu:

```
sudo apt install libasound2-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxkbcommon-dev libwayland-dev libegl-dev libdbus-1-dev
```

```
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Other presets: `release`, `sanitize` and `sanitize-thread` (GCC or Clang), and `sanitize-msvc`.

Code is formatted with clang-format 20.1.8.

## Reference material

Two things are used during development but aren't part of this repository, and Git ignores both:

- `sunvox/`: the SunVox 1.3b engine source. The [reference renderer](tools/reference/README.md) needs it, and so do two tests that are left out without it.

  ```
  git clone https://github.com/bohwaz/sunvox sunvox
  git -C sunvox checkout 7376fbe9f9bca92be1e17aefaac2e68b558d8357
  ```

- A saved copy of the [SunVox user manual](https://warmplace.ru/soft/sunvox/manual.php), which is copyrighted.

## Licence

BSD-3-Clause; see [LICENSE](LICENSE). [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists dependencies and [PROVENANCE.md](PROVENANCE.md) lists ported code.
