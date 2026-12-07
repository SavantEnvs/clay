// Shared helpers for the clay fuzz harnesses (mayhem/harnesses/fuzz_*.c).
//
// clay is a single-header immediate-mode layout library: its untrusted input is whatever an
// application passes through the public API (text strings, the element declaration tree, per-frame
// pointer/scroll/dimension state). Each harness decodes the fuzz input into calls on that API.
//
// State: clay keeps a global context (hash maps, scroll state, text-measure cache). Every input
// re-runs Clay_Initialize on the same arena, which rebuilds the context from scratch, so an input's
// result depends only on that input. The capacities (max elements / measure-cache words) are set
// once in fuzz_init() and never changed by an input.
#ifndef CLAY_FUZZ_COMMON_H
#define CLAY_FUZZ_COMMON_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CLAY_IMPLEMENTATION
#include "clay.h"

// Fold a float into a checksum by its bits (a float-to-int cast of a negative value is UB).
static inline uint32_t fz_fbits(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

typedef struct {
    const uint8_t *p;
    size_t n;
} fz_reader;

static inline uint8_t fz_u8(fz_reader *r) {
    if (r->n == 0) return 0;
    r->n--;
    return *r->p++;
}
static inline uint16_t fz_u16(fz_reader *r) {
    uint16_t lo = fz_u8(r);
    return (uint16_t)(lo | ((uint16_t)fz_u8(r) << 8));
}
// A float in [-limit, limit] in 1/4 steps; never NaN/inf (the API takes app-supplied floats, and an
// application computes them, so huge or non-finite values are not the untrusted-data case we model).
static inline float fz_float(fz_reader *r, float limit) {
    float v = (float)(int16_t)fz_u16(r) / 4.0f;
    if (v > limit) v = limit;
    if (v < -limit) v = -limit;
    return v;
}
static inline float fz_ufloat(fz_reader *r, float limit) {
    float v = (float)fz_u16(r) / 4.0f;
    return v > limit ? limit : v;
}

// Deterministic text measurement: every byte is read (so ASan sees an out-of-bounds slice), each
// glyph is fontSize/2 wide plus letterSpacing, a line is lineHeight (or fontSize) tall.
static uint32_t fz_measure_sink;
static Clay_Dimensions fz_measure(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData) {
    (void)userData;
    uint32_t acc = 0;
    for (int32_t i = 0; i < text.length; i++) acc += (uint8_t)text.chars[i];
    fz_measure_sink += acc;
    float glyph = (float)config->fontSize / 2.0f + (float)config->letterSpacing;
    float h = config->lineHeight ? (float)config->lineHeight : (float)config->fontSize;
    return (Clay_Dimensions){ glyph * (float)text.length, h };
}

// The documented caller errors (capacity exceeded, duplicate id, percentage over 1, floating parent
// not found, unbalanced open/close, ...) are what an application can trigger with bad input; clay
// reports them and carries on, so they are ignored. CLAY_ERROR_TYPE_INTERNAL_ERROR is raised only by
// clay's own array bounds checks (Clay__Array_RangeCheck / Clay__Array_AddCapacityCheck), which then
// return a default element or drop the add. All arrays share one arena, so ASan cannot see such an
// out-of-range access: this callback is the only signal, so it aborts (clay.h: "It would be wonderful
// if you could report this").
#include <stdio.h>
static void fz_error(Clay_ErrorData e) {
    if (e.errorType != CLAY_ERROR_TYPE_INTERNAL_ERROR) return;
    fprintf(stderr, "clay internal error: %.*s\n", (int)e.errorText.length, e.errorText.chars);
    abort();
}

static void *fz_memory;
static uint32_t fz_memory_size;

static void fz_init_once(void) {
    if (fz_memory) return;
    // Smaller than the defaults so a fuzz input can reach the capacity-exceeded paths cheaply.
    Clay_SetMaxElementCount(512);
    Clay_SetMaxMeasureTextCacheWordCount(2048);
    fz_memory_size = Clay_MinMemorySize();
    fz_memory = malloc(fz_memory_size);
}

// Fresh context for this input on the shared arena.
static void fz_reset(Clay_Dimensions dims) {
    fz_init_once();
    Clay_SetCurrentContext(NULL);
    Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(fz_memory_size, fz_memory);
    Clay_Initialize(arena, dims, (Clay_ErrorHandler){ fz_error, NULL });
    Clay_SetMeasureTextFunction(fz_measure, NULL);
}

// Read every render command the way a renderer does, including every byte of each text slice.
static uint32_t fz_walk_sink;
static void fz_walk(Clay_RenderCommandArray cmds) {
    uint32_t acc = 0;
    for (int32_t i = 0; i < cmds.length; i++) {
        Clay_RenderCommand *c = Clay_RenderCommandArray_Get(&cmds, i);
        acc += c->id + (uint32_t)c->commandType + fz_fbits(c->boundingBox.width);
        if (c->commandType == CLAY_RENDER_COMMAND_TYPE_TEXT) {
            Clay_StringSlice s = c->renderData.text.stringContents;
            for (int32_t j = 0; j < s.length; j++) acc += (uint8_t)s.chars[j];
        }
    }
    fz_walk_sink += acc;
}

// Text bytes copied to an exact-size heap buffer (no NUL), so over/under-reads hit a redzone.
static Clay_String fz_string(const uint8_t *p, size_t n, char **owned) {
    char *buf = malloc(n ? n : 1);
    if (n) memcpy(buf, p, n);
    *owned = buf;
    return (Clay_String){ .isStaticallyAllocated = false, .length = (int32_t)n, .chars = buf };
}

#endif
