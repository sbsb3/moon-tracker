// Replaces the archive's platform layer (memory, files, time, sound, debug) for offline rendering.
// Written for this project against the archive's headers; nothing is copied from it.
//
// It differs from the original on purpose, so that every run gives the same output:
//  - new memory is zeroed, where the original leaves it uninitialised;
//  - the clock is constant, because the archive seeds its random generator from it.

#include "core/core.h"
#include "core/debug.h"
#include "filesystem/v3nus_fs.h"
#include "memory/memory.h"
#include "sound/sound.h"
#include "time/timemanager.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static_assert(sizeof(void*) == 4 && sizeof(long) == 4,
              "The archived engine stores pointers in int: build it for a 32-bit target");

// Memory. The size is kept in front of each block because the archive asks for it.

namespace {

struct alignas(std::max_align_t) BlockHeader {
    unsigned long size;
};

BlockHeader* header_of(void* block) { return static_cast<BlockHeader*>(block) - 1; }

[[noreturn]] void fail(const char* message) {
    std::fprintf(stderr, "reference_renderer: %s\n", message);
    std::exit(1);
}

} // namespace

void* mem_new(unsigned long, unsigned long size, const UTF8_CHAR*, unsigned long) {
    if (size > 0x7FFFFFFFUL - sizeof(BlockHeader)) {
        fail("allocation too large");
    }
    auto* header = static_cast<BlockHeader*>(std::calloc(1, sizeof(BlockHeader) + size));
    if (!header) {
        fail("out of memory");
    }
    header->size = size;
    return header + 1;
}

void mem_free(void* block) {
    if (block) {
        std::free(header_of(block));
    }
}

void* mem_resize(void* block, int new_size) {
    void* resized = mem_new(HEAP_DYNAMIC, static_cast<unsigned long>(new_size), "", 0);
    if (block) {
        const unsigned long old_size = header_of(block)->size;
        const unsigned long wanted = static_cast<unsigned long>(new_size);
        std::memcpy(resized, block, old_size < wanted ? old_size : wanted);
        mem_free(block);
    }
    return resized;
}

long mem_get_size(void* block) { return block ? static_cast<long>(header_of(block)->size) : 0; }

void mem_set(void* block, unsigned long size, unsigned char value) {
    if (block) {
        std::memset(block, value, size);
    }
}

void mem_copy(void* dest, const void* src, unsigned long size) {
    if (dest && src) {
        std::memcpy(dest, src, size);
    }
}

void mem_strcat(char* dest, const char* src) {
    if (dest && src) {
        std::strcat(dest, src);
    }
}

long mem_strcmp(const char* a, const char* b) { return std::strcmp(a, b); }
int mem_strlen(const char* text) { return text ? static_cast<int>(std::strlen(text)) : 0; }
void mem_on() {}
void mem_off() {}

// Files. A V3_FILE holds a FILE*, which fits because the target is 32-bit.

namespace {

std::FILE* file_of(V3_FILE file) { return reinterpret_cast<std::FILE*>(file); }

} // namespace

V3_FILE v3_open(const UTF8_CHAR* name, const UTF8_CHAR* mode) {
    return reinterpret_cast<V3_FILE>(std::fopen(name, mode));
}

int v3_close(V3_FILE file) { return std::fclose(file_of(file)); }

ulong v3_read(void* data, ulong size, ulong count, V3_FILE file) {
    return static_cast<ulong>(std::fread(data, size, count, file_of(file)));
}

ulong v3_write(void* data, ulong size, ulong count, V3_FILE file) {
    const auto written = std::fwrite(data, size, count, file_of(file));
    if (written != count) {
        fail("write failed");
    }
    return static_cast<ulong>(written);
}

int v3_seek(V3_FILE file, long offset, long origin) {
    return std::fseek(file_of(file), offset, static_cast<int>(origin));
}

int v3_eof(V3_FILE file) { return std::feof(file_of(file)); }
void v3_putc(int value, V3_FILE file) { std::fputc(value, file_of(file)); }

ulong v3_get_file_size(const UTF8_CHAR* name) {
    std::FILE* file = std::fopen(name, "rb");
    if (!file) {
        return 0;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fclose(file);
    return size > 0 ? static_cast<ulong>(size) : 0;
}

// Time and sound.

ticks_t time_ticks() { return 0; }
ticks_t time_ticks_per_second() { return 1000; }

sound_struct g_snd = {};

void sound_stream_play() {}
void sound_stream_stop() {}

// The archive's progress messages aren't needed.

void dprint(const UTF8_CHAR*, ...) {}
