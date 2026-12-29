# CLAUDE.md

An open-source modular tracker inspired by SunVox, written in C++20 with CMake and licensed BSD-3-Clause. It imports `.sunvox` files and saves to its own format. Objects in the style of Pure Data (Phase 8) and Pure Data patches (Phase 9) come later; Max support has been dropped.

Read `ROADMAP.md` for scope, architecture and phases. Work on the current phase unless asked otherwise. When a decision changes, update both files.

Read `GUI-ROADMAP.md` before working on the interface. It plans the way to parity with SunVox in stages G1 to G8, alongside Phase 7. G1, the layout, G2, input, G3, the pattern editor, G4, modules, G5, the timeline, G6, playing and recording, and G7, project and preferences, are built: in G7, templates, merging, backups, the time grid, themes, toolbars, MIDI input settings, WAV export per module, Help and About, MIDI channels per module, the sound driver and rate, the log, MIDI files, and sync with a MIDI clock are built. G8, the module editors, is built too: curves and scales, the Sampler's envelopes, vibrato and samples by note, and the SpectraVoice's harmonics as a spectrum, songs edited inside a MetaModule, and zoom, AIFF, FLAC, OGG and MP3 files, raw data and XI instruments for the Sampler are built, and so are recording into the Sampler and pictures of the envelopes of ADSR and FMX. Every item of G8 is built. Update its status and coverage lists when something is built.

**Current state: Phases 0 to 6 are built and pass locally; CI hasn't run yet.** Phase 1 still lacks a set of redistributable test songs, Phase 3, the 14 archived modules, a listening comparison of `tune.sunvox`, and Phase 5, real-time audio and MIDI, tests with device changes and a real MIDI keyboard. Phase 6, the interface, still needs somebody to write a song with it, and the project a name before its first public release. Phase 7, modern features, has begun: its pattern effects are done, and so are MIDI output, the event modules, such as MultiSynth, MetaModule, and larger patterns and supertracks. Of the remaining modules, ADSR, Analog Generator, Amplifier, Compressor, DC Blocker, DrumSynth, EQ, Feedback, FFT, Filter Pro, FMX, Input, Modulator, Pitch Detector, Pitch Shifter, Smooth, Vibrato, Vorbis player and WaveShaper are built. GPIO is declined, so all modules are done. The importer for MOD and XM files is built too, which completes the list of Phase 7, but no real song has been tried with it. Phase 8, objects in the style of Pure Data, has begun with links to controllers; the objects come next. The modules of the archive have the settings that they got later, and the Sampler plays the effect inside it, which the interface can edit (`effect_view.cpp`).

## Commands

- Build and test: `cmake --preset debug`, `cmake --build --preset debug`, `ctest --preset debug`. Other presets: `release`, `sanitize` and `sanitize-thread` (GCC/Clang), `sanitize-msvc`.
- Run the interface: `tracker_app [SONG]`, built in `src/app`. `--folder DIR` keeps its settings and autosaved songs apart from the user's, `--silent` uses no sound card, and `--screenshot FILE.bmp` saves a picture and quits. With `SDL_VIDEO_DRIVER=dummy` no window appears.
- Inspect a file: `tracker_dump [--events] <file>`, built in `tools/dump` under the build folder.
- Render a song: `tracker_render [--rate HZ] [--seconds MAX] <in> <out.wav>`, built in `tools/render`. Takes `.sunvox` files and our own.
- Play a song: `tracker_play [--mute] [--loop] [--edit] [--listen] [--midi MODULE] <file>`, built in `tools/play`. `--edit` changes the song at random all the time, `--mute` keeps the sound card silent, `--listen` lets Input modules hear the system's sound input, and `--list` shows the devices.
- Save a song in our own format: `tracker_convert <in> <out.tracker>`, built in `tools/convert`. It reads `.sunvox`, MIDI, XM and MOD files too, and writes a MIDI file if the output ends in `.mid`.
- Measure the modules' processor use: `tracker_bench`, built in `tools/bench`. Use the `release` preset.
- Fuzz (Clang and Ninja): `cmake --preset fuzz`, `cmake --build --preset fuzz`, `build/fuzz/fuzz/make_seeds <corpus> <projects> <sounds> <themes> <midi> <xm>` with existing folders, `build/fuzz/fuzz/fuzz_sunvox -dict=fuzz/sunvox.dict <corpus>`, the same with `fuzz_engine`, `fuzz_project -dict=fuzz/project.dict <projects>`, `fuzz_wav <sounds>` (all sound files and XI instruments), `fuzz_theme <themes>`, `fuzz_midi <midi>` and `fuzz_xm <xm>` (XM and MOD files). On Windows, put the folder of `clang_rt.asan_dynamic-x86_64.dll` on `PATH` first.
- Reference renderer (32-bit, separate CMake project): `cmake -S tools/reference -B build/reference -A Win32`, `cmake --build build/reference --config Release`, `ctest --test-dir build/reference -C Release`. Leave out `-A Win32` on Linux. Configure the main build afterwards to get the `reference_*` tests, which compare our engine with it.
- Format with clang-format 20.1.8, the version CI uses; other versions may disagree.

## Folders

- `sunvox/`: third-party SunVox 1.3b source with its own git history. Ignored by our Git; `README.md` has the pinned commit. **Read-only reference.** Don't edit, reformat or build inside it; copy what a test needs elsewhere.
- `WarmPlace.ru. SunVox User Manual - warmplace.ru.md`: saved copy of the current manual. Ignored by our Git. Read-only. Search by section title; most headings are plain text without `#`. The Kicker and Feedback headings are missing from this copy: their text runs on under Input and Ctl2Note.
- `../pure-data`: a checkout of Pure Data 0.57-1, outside this repository. Read-only reference for objects and libpd.
- `gui.mkv`: a recording of SunVox's interface, described in `GUI-ROADMAP.md`. Ignored by our Git.
- `src/core/`: the project model, `pattern_edit` with the tools for a single pattern, `links` with the outputs of modules and the controllers that links lead to, `metamodule` with the layout of a MetaModule's data, `edit` with everything that an editor does to it, and `History` for undo.
- `src/formats/`: file readers and writers. `project_reader.cpp` and `project_writer.cpp` handle our own format, for songs and for single modules, on top of `zip`, `inflate` and `json`; `read_song()` and `read_module()` take either format; `midi_file` reads and writes MIDI files; `xm_reader` and `mod_reader` read songs of FastTracker and ProTracker into the same `XmSong`; `read_sound()` in `sound.h` reads any sound file, with `wav_reader`, `aiff_reader`, `flac_reader`, `ogg_reader` (Vorbis) and `mp3_reader` (on top of dr_mp3, compiled in `dr_mp3.cpp`), and `read_raw_sound()` takes files without a known format; `xi_reader` reads whole instruments, and shares `xi_parts.h` with the XM reader; `replace_file()` saves safely. `ByteReader` and `ChunkReader` do the bounds checks; `sunvox_import` builds the model and lists issues.
- `src/modules/`: the module API (`module.h`), the registry and the modules. `basic_module.h` has what they share (controller storage, splitting blocks at events, voices, effect memory) and `dsp.h` the common arithmetic, `event_tools.h` that of modules that send events, `fourier.h` the Fourier transform, or `delay_time.h` the units of delays.
- `src/engine/`: `Sequencer` turns patterns into events, `LivePatterns` holds what effects 38 to 3D have changed in them, `RenderPlan` orders the graph, `Engine` runs both. `Engine::prepare_update()` and `apply()` change the project during playback. `Player` connects an engine with the control, MIDI and audio threads through `SpscQueue`, `Signals` has the latest sound of each module for the interface (its wave, its spectrum and its stereo image), and `MidiPlayer` turns MIDI messages into notes, `ModuleMidi` turns what modules get into messages for MIDI devices, which `MidiSender` carries to the thread that sends them, and `MidiSync` lets another device start and stop the song and set its tempo. `Performance` reports live notes and controller changes with their place in the song, for recording; `Metronome` clicks. `SoundRecorder` carries the sound that modules record, such as a Sampler, to the control thread. `MetaModule` is a module with an engine inside; `create_module()` in `module_factory.h` knows it and everything in the registry. Rendering is split at ticks and at delayed cells, so events from patterns are at offset 0, but those from other modules can be at any frame.
- `src/io/`: `AudioDevice` (miniaudio), and `MidiInput` and `MidiOutput` (RtMidi), which depend on nothing else of ours. Only `tracker_play` and the tests use them; `TRACKER_BUILD_IO=OFF` leaves them out.
- `src/editor/`: what the interface does without drawing: `Document`, `Autosave`, `Export`, new modules with their defaults, `module_tools` with what can be done with modules and their controllers, `make_metamodule`, `song_stack` with the songs inside MetaModules that are open, `recording`, which makes a pattern of what was played, `merge`, which adds one song to another, `midi_import` and `midi_export` for MIDI files, `xm_import` for XM and MOD files, `song_import` with `read_any_song()`, which takes every kind of song, `brush` with the last chord or a copied block, the data of Sampler (with its envelopes and the effect inside), SpectraVoice, MetaModule and Vorbis player modules, `frame_view` with the part of a sample that is shown, `analyser` with the spectrum of a module's sound, `curves` with those that modules keep in their data (a new one is a row in its table), `adsr` with the envelopes that ADSR and FMX set with controllers, how pattern fields are shown and typed, the time grid, and `midi_settings`, the filter for MIDI input. Which modules play a MIDI channel is decided in `midi_map()` of `module_tools`.
- `src/app/`: the interface, with Dear ImGui. `App` has the menus, dialogs and shortcuts, `Session` the song with its player and what is selected, `PatternTools` the windows of the pattern's tools, `ThereminView` the Touch Theremin, and each panel a view. They know neither SDL nor devices: `Platform` stands between, and `main.cpp` implements it. `TRACKER_BUILD_APP=OFF` leaves it out, and without `TRACKER_BUILD_IO` only `main.cpp`.
- `tests/`: unit tests, using doctest. `modules_test.cpp` checks every module with events at any frame, several sample rates and block sizes: it takes the types from `engine::module_types()`. `sunvox_builder.h` assembles test files, `instrument_data.h` the data of Sampler and SpectraVoice modules, `ogg_data.h` that of Vorbis players, and `metamodule_data.h` that of MetaModules. `xm_data.h` writes small XM and MOD files. `playback_songs.h` holds the songs used for the reference comparison and for block-size invariance: add songs there for new modules. `all_songs()` adds those that the archive can't play, such as later effects. `interface_test.cpp` runs the interface without a window, with simulated keys and mouse. The sample song test is built only if `sunvox/` is present.
- `tools/bench/`: `tracker_bench`, which measures each module.
- `tools/play/`: `tracker_play`, which plays songs in real time.
- `tools/dump/`: `tracker_dump`, which prints a file's contents and issues.
- `tools/render/`: `tracker_render`, the command-line renderer.
- `tools/convert/`: `tracker_convert`, which saves songs in our own format or as MIDI files.
- `docs/project-format.md`: the specification of our own format, also for single modules.
- `docs/pattern-effects.md`: what every pattern effect and note command does, how close they are to SunVox, and which details are guesses. A new effect also goes into `is_supported_effect()` in `project_check.cpp` and `random_edits.h`.
- `docs/event-modules.md`: how modules send events to each other, what each of these modules does, how close they are to SunVox, and the guesses.
- `docs/effect-modules.md`: the effects written without source and the LFO, the later settings of Delay, Distortion, Echo, Filter, Flanger, Loop, Reverb and Vocal Filter, how close they are to SunVox, and the guesses.
- `docs/adsr.md`: how the ADSR works, how close it is to SunVox, and the guesses.
- `docs/analog-generator.md`: how the Analog Generator works, how close it is to SunVox, and the guesses.
- `docs/drum-synth.md`: the same for the DrumSynth.
- `docs/generator.md`: the later waveforms of the Generator, what it does differently in songs of older versions, how close it is to SunVox, and the guesses.
- `docs/kicker.md`: what later versions changed in the Kicker, what it does differently in songs of older versions, how close it is to SunVox, and the guesses.
- `docs/sampler.md`: the later settings and envelopes of the Sampler, the effect inside it, how it records, which instruments sound as in SunVox 1.3b, how close it is to SunVox, and the guesses.
- `docs/spectravoice.md`: the later harmonics of the SpectraVoice, what it does differently in songs of older versions, how close it is to SunVox, and the guesses.
- `docs/feedback.md`: how two Feedback modules allow a loop, and the guesses. `core::delays_sound()` knows such links, and the engine delays their sound, so `RenderPlan` has no order for them.
- `docs/vorbis-player.md`: how the Vorbis player works, how close it is to SunVox, and the guesses.
- `docs/fm.md`: what later versions changed in the FM, what it does differently in songs of older versions, how close it is to SunVox, and the guesses.
- `docs/fmx.md`: how the FMX works, whose operators share the ADSR's envelope (`envelope.h`), how close it is to SunVox, and the guesses.
- `docs/input.md`: how sound from outside gets to the Input module, when a device records, and the guesses.
- `docs/pitch-detector.md`: how the Pitch Detector finds notes, how close it is to SunVox, and the guesses.
- `docs/fft.md`: what the FFT does with the spectrum, how close it is to SunVox, and the guesses.
- `docs/filter-pro.md`: how the Filter Pro and the LFO that it shares with the Filter (`filter_lfo.h`) work.
- `docs/modulator.md`: the same for the Modulator.
- `docs/metamodule.md`: how a song inside a module plays, its data, how close it is to SunVox, and the guesses.
- `docs/midi-files.md`: what is kept when MIDI files are read and written, and the guesses.
- `docs/xm-files.md`: how XM and MOD files become songs, what is left out, how that compares with SunVox, and the guesses.
- `docs/midi-output.md`: how modules play MIDI devices, when messages are sent, and the guesses.
- `docs/sync.md`: how the song follows another MIDI device, and the guesses.
- `docs/supertracks.md`: how patterns share tracks, where ours differs from SunVox, and the guesses. In `Sequencer`, read cells with `live_.event_at()`, because effects can change them. Tracks and effects then belong to a supertrack instead of a playing pattern, so go through `for_each_track()`.
- `fuzz/`: libFuzzer targets for the importer, the engine, the project format, sound files and XI instruments, themes, MIDI files, and XM and MOD files, with seeds and dictionaries.
- `tools/reference/`: renders songs with the archived engine. Its README lists how it differs from the original.

## Licence rules

- **Never copy or port from `sunvox/sunvox_api_examples/mod2sunvox/main/lib_psytexx/`.** It is GPL v2 or later. Don't use it as the basis for a MOD/XM importer.
- Code ported from `sunvox/sunvox_engine/` keeps Alex Zolotov's BSD notice and gets an entry in `PROVENANCE.md`: source path, what changed, any earlier origin.
- Reverb (FreeVerb) and Filter (musicdsp.org) have confirmed origins, recorded in `PROVENANCE.md`.
- Check a dependency's licence before adding it. GPL code stays out of the main tree.
- Paraphrase the manual; don't paste its text or images into the project.
- Don't decompile SunVox or commit its binaries. Don't imply endorsement by its author.

## Reference: where things are in the archive

Paths are under `sunvox/sunvox_engine/`.

| Topic | Location |
| --- | --- |
| Pattern event, limits, engine state | `sunvox_engine.h` |
| Song loader and chunk IDs | `sunvox_engine.cpp`, `sunvox_load_song` |
| Notes, controllers, effects | `sunvox_engine.cpp`, `sunvox_handle_command` |
| Per-tick effects | `sunvox_engine.cpp`, `sunvox_handle_std_effects` |
| Tick loop and rendering | `sunvox_engine.cpp`, `sunvox_render_piece_of_sound` |
| Module interface | `psynth/psynth.h` |
| Graph rendering | `psynth/psynth_net.cpp`, `psynth_render` |
| Modules | `psynth/psynths_*.cpp` |
| Sample song | `../sunvox_api_examples/interactive_sound/make/tune.sunvox` |

## Domain facts

- 1 beat = 24 ticks. A line lasts TPL ticks. Tick length in seconds = 60 / BPM / 24.
- The archive keeps tick length in samples as 24.8 fixed point: `((rate * 60) << 8) / bpm / 24`. Match its rounding when comparing with reference renders.
- Pitch value = 30720 − note × 256, so 256 units are one semitone and **lower values are higher notes**. Frequency = 2^((30720 − pitch) / 3072) × 16.3339 Hz.
- Slide effects 01–03 use 64 units per semitone; the archive multiplies them by 4.
- Effects 40 to 5F round down to whole ticks in SunVox, in songs of any version. `Project::whole_tick_delays` says so for imported songs; ours are exact.
- Where pattern playback differs between the archive and SunVox 2.1.4d, `Sequencer` follows 2.1.4d, which plays old songs that way too. To measure it, let a pattern play a MultiSynth into Pitch2Ctl and Velocity2Ctl, and read these from the level of amplifiers.
- `PatternSlot::row()` is a place on the timeline, `supertrack()` the one of 64 that it plays on.
- Pattern event, 8 bytes: note, velocity, module, reserved, u16 `CCEE`, u16 `XXYY`. Notes are 1-based, 0 is empty and 128 is note off; `NoteEvent` has the other commands, of which 133 (set pitch), 134 (previous track) and 140 (stop module) are newer than the archive. Velocity is stored plus one, with 0 meaning default. Module numbers are stored plus one; newer files use the reserved byte as their high byte.
- Controller automation runs from 0 to 0x8000. Type 0 controllers scale it to their range; type 1 use the value directly, clamped.
- With a module number and no note, a controller change is global. Otherwise it is offered to the module as local to that voice first.
- Flags of a pattern slot (`PFFF`), measured with SunVox 2.1.4d: 1 clone, 8 mute, 0x10 solo. Once a pattern is solo, only solo ones play, but none that is muted. Silent patterns still count for the length of the song, but their effects don't act. `REPS` is the line from which a song repeats.
- `.sunvox` is a flat little-endian list of chunks: 4-byte ID, u32 size, data. A project starts with an empty `SVOX` chunk, a single module with `SSYN`. `PEND` ends a pattern slot and `SEND` a module slot; empty slots still count towards numbering.

The archive is evidence for 1.3b behaviour only. For later features use the manual, check the file format against real files, and measure the SunVox library: its `sv_get_module_ctl_*` functions give the controller tables, and `sv_audio_callback2` sends a signal through the Input module. Download it outside the repository. Record guesses as guesses.

SunVox can play a module differently in songs of older versions. To see that, save a song with the library, change its `VERS` and `BVER` chunks and load it again; `BVER` is the one that counts.

When measuring: call `sv_update_input()` after adding the Input module, and set its channels to stereo. Set controllers with `sv_send_event()`, as patterns do: `sv_set_module_ctl_value()` rounds down. The library doesn't run below 44100 Hz: asked for less, it uses 44100, so check `sv_get_sample_rate()`.

## Engine rules

On the audio thread:

- No allocation, locks, file or network access, logging or exceptions.
- No unbounded loops over user data.
- Edits arrive through lock-free queues as prepared data; free old data on another thread.
- Anything that a song version owns belongs in `Engine::Song`, so that an update replaces it. State that must survive an edit is moved in `Engine::apply()` or `Sequencer::continue_from()`, without allocating.

Everywhere:

- `core`, `engine`, `modules` and `formats` don't depend on the interface or audio devices.
- Output must not depend on the host's block size. Split at ticks and give events sample offsets.
- No mutable global state; several engines must run side by side.
- Randomness comes from a seeded generator owned by the engine instance.
- Handle denormals, and smooth controller changes that would click. If smoothing breaks a match with the reference, note it in the test.
- Write 64-bit-safe code with fixed-width types for file data. The archive casts pointers to `int` and assumes 32-bit `long`; don't carry that over.

## Interface

- Follow SunVox's layout, gestures and default shortcuts, but use our own colours, icons, font and texts. `GUI-ROADMAP.md` has the stages.
- Every change of the song goes through `Session::edit()`, with a name for the undo menu. Changes that belong together, such as those of a moving slider, share a `merge` key, which ends with `end_merge()`.
- `Session::project()` is the song that is shown, which can be inside a MetaModule, and `document()` has the outermost one. Saving, exporting and everything else about the whole song uses the document. `Session::songs` changes with every other song that is shown: compare it in caches and in callbacks that keep a slot.
- `edit()` replaces the project. References into the old one stay valid until the next frame, but show the old state.
- Logic that doesn't draw belongs in `core/edit` or `src/editor`, where it can be tested alone.
- Everything must work with the keyboard alone. New actions go into the table in `shortcuts.cpp`; their IDs are permanent once released. Each needs a chord in both presets, and a chord must not mean two things in one panel (a test checks both). Shortcuts of the pattern also work from other panels, so a canvas that uses a key itself sets `Session::used_key`. Canvases handle the arrow keys themselves (`ImGuiWindowFlags_NoNav`).
- Several patterns or modules can be selected: actions use `Session::patterns()` and `modules()`, and the functions for several slots in `core/edit`. Only what shows a single object uses the current one, `pattern_slot` or `module`.
- Tools of the pattern work on `Session::block()` and `columns()`, and say in `Session::message` or their window why nothing happened.
- Text from files is data: show it with `text()` or `draw_text()`, never as a format or a label.
- Sizes follow the font size, so that text can be scaled.
- Colours come from `Session::theme` (`theme.h`), and icons are shapes (`icons.h`). A new colour needs a value for each theme and a row in the table of `theme.cpp`. `theme.cpp` must not need Dear ImGui, so that it can be fuzzed alone.
- `toolbar.h` turns the text of a toolbar into items, and `App::draw_toolbar()` shows them. A click there takes the focus from the panels, so use `last_focused_` for what depends on it.
- `layout.h` decides how the panels share the window. Headers and toolbars are one line high and leave out what doesn't fit (`header_fits()`), so everything in them must also be in a menu or dialog.
- Texts for Help are in `help.cpp`, with action IDs in brackets for the shortcuts. `notices.cpp` is made by CMake from `LICENSE` and `THIRD_PARTY_NOTICES.md`, so keep these complete.

## File readers

- Treat every file as hostile. Check sizes, counts and indexes before use, with overflow-safe arithmetic and overall limits.
- Read fields byte by byte; never cast file data to a struct.
- Keep unknown chunks and module types, and report them to the user.
- The archived loader does none of this. Use it to learn meaning, not structure.

## Project format

- A new field in `core::Project` must be written, read, copied in `without_data()` of `history.cpp` if it belongs to a module, and added to `docs/project-format.md` and `tests/project_example.h`. `write_project()` compares what it reads back, so a field that is only written makes saving fail; one that is neither written nor read does too, once it differs from its default.
- Any change to what is written needs a new version, a migration and a new file in `tests/data/`, as the specification says. Before the first public release, version 1 may still change.

## Modules

- Built-in modules, Pd-style objects and Pd patches share one API. Don't add special cases for one kind to the engine.
- `src/modules` may use the readers in `src/formats`, but not the other way round.
- A module gets its samples and similar data through `load_data()`, off the audio thread and before `prepare()`. The data comes straight from a file, so check it there.
- A module that needs its inputs one by one, such as for a side chain, sets `separate_inputs` and reads `ProcessArgs::links`.
- Sound from a device arrives in `ProcessArgs::outside`, which has nulls most of the time. A device may only record if the user has chosen an input and the song has an Input module (`Session::wants_to_listen()`).
- A module records sound with `ProcessArgs::sound_output`, which is null unless a `Player` runs it. The engine ends a recording whose module is replaced. `Session::store_sound_take()` puts it into the song.
- A module sends events with `ProcessArgs::event_output`, which may be null, and sets `sends_events` and `sends_notes` in its descriptor. It has to end every note that it began, also on `all_notes_off` and `stop`.
- A link with a target (`core::link_target()`) leads to one controller: it carries values, but neither sound nor notes. Whoever walks over `inputs` for sound or for loops has to look at it. A module that sends values sets `sends_values`.
- A module that sends a frequency uses `EventOutput::set_hertz()`, which goes by the range of each receiver, instead of `automate()`.
- A new controller also raises the number in `BasicModule<Type, N>`.
- A module whose controllers depend on its data sets `controllers_from_data`, and gets its data before their values. Outside the engine, use `editor::module_type_of()` to see them. Their names come from files.
- Problems that only show in `prepare()` go into `issues()`.
- An effect implements `begin_again()`, which resets it on the audio thread without allocating, because a Sampler can contain it. Allocate in `prepare()` and let that call it.
- A module inside a module is made with `PrepareInfo::create`, which knows all types, with `inside_effect` set. If a controller only needs `prepare()` with certain data, set `prepare_block`.
- A setting that SunVox keeps in a module's data instead of among its controllers is a controller with `option`. The engine and the interface read and write it there.
- An option that is 1 for off in a file but 0 for off in patterns, such as a MetaModule's event output, sets `inverted`.
- SunVox stores settings with a sign from their minimum up. Keep the stored range, and set `zero`.
- A controller whose changes have no effect before `prepare()` needs `needs_prepare`: the engine then replaces the module when an edit changes it.
- A controller whose range depends on a unit has `unit_maxima`: the module then takes changes with `take_change()`, and the interface gets its range from `editor::module_type_of()`. `unit_minima` and `fixed_max` are for ranges that also begin elsewhere or don't follow the unit, as in old songs with an LFO.
- Module IDs and controller IDs are permanent once released. Controller order matters for imported songs, so keep an explicit mapping from SunVox controller numbers.
- What SunVox does differently for songs of older versions goes into `adapt_to_version()` of the importer, as an option of the module: the engine knows no versions.
- An unavailable module becomes a placeholder that loses no data on save.
- Pd-style objects, such as Drunk and Gate, are our own ordinary modules and don't use libpd. `ROADMAP.md` has their design.
- Support for Pd patches is optional at build time. libpd locks and allocates, so it must not run on the audio thread. Patches are untrusted.

## Tests

- Every ported module gets a comparison with the archived engine, with its tolerance written down. Don't loosen a tolerance just to pass a test; explain the difference first.
- Every engine feature gets a block-size invariance test. Anything that keeps state during playback must also survive an update without changes (`engine_update_test.cpp`).
- `random_edits.h` makes the edits for the tests, the engine's fuzz target and `tracker_play --edit`: add new kinds of edits there.
- Every file reader gets malformed-input tests and a fuzz target.
- Commit only test songs, samples and patches that we made or may redistribute.
