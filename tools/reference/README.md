# Reference renderer

Renders a `.sunvox` file to a WAV file with the archived SunVox 1.3b engine, compiled unmodified. Our own engine is compared with its output. It is a test tool and is never shipped.

Only open files you trust: the archived loader doesn't check its input.

## Build

Get the archive first, as described in the main [README](../../README.md). The build must be 32-bit, because the archive stores pointers in `int`.

Windows, with Visual Studio:

```
cmake -S tools/reference -B build/reference -A Win32
cmake --build build/reference --config Release
ctest --test-dir build/reference -C Release
```

Linux, with GCC and its 32-bit libraries (`g++-multilib` on Debian and Ubuntu): the same commands without `-A Win32`. macOS can't build 32-bit programs.

## Use

```
reference_renderer [--rate HZ] INPUT.sunvox OUTPUT.wav
```

The output is 32-bit float stereo, 44100 Hz by default. Peaks above 1.0 are normal; nothing is clipped.

## Compare our engine with it

Build the reference renderer first, then configure the main project again: it looks in `build/reference` and adds the `reference_*` tests, which split the songs between them and can run at the same time. For another location, set `TRACKER_REFERENCE_RENDERER`. They render the songs of `tests/playback_songs.h` and the archive's `tune.sunvox` with both engines and compare every sample.

## Differences from the original program

- **Clock:** always zero. The archive seeds its random generator from the clock when it creates a pattern, and that generator fills the Generator module's noise table and sets SpectraVoice phases. With a real clock, renders could differ between runs.
- **Memory:** new blocks are zeroed; the original leaves them uninitialised.
- **Arithmetic:** SSE2. The original build used GCC for i686 without SSE options, so it probably used x87, which rounds differently.
- **Export:** our own loop with the same start-up steps and block size as `sunvox_export_to_wav`, which can't finish without an audio thread.

Repeated runs of one build give identical files. Different compilers may not, so compare those with a tolerance.
