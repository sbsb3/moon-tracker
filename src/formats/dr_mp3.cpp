// Compiles dr_mp3, which is a single header. Without SIMD, a file sounds the same on every machine.
#define DR_MP3_NO_STDIO
#define DR_MP3_NO_SIMD
#define DR_MP3_FLOAT_OUTPUT
#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>
