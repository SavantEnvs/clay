// Known-answer layout tests for clay through its public API (upstream ships no unit tests).
// Each test lays out a small tree and checks the resulting bounding boxes / render commands.
// Prints "PASS <name>" or "FAIL <name>: ..." per test; exit status is the failure count.
#define CLAY_IMPLEMENTATION
#include "clay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int failures, passes;

// Each glyph is 10 px wide, each line 20 px tall.
static Clay_Dimensions measure(Clay_StringSlice t, Clay_TextElementConfig *c, void *u) {
    (void)c; (void)u;
    return (Clay_Dimensions){ 10.0f * (float)t.length, 20.0f };
}
static void err(Clay_ErrorData e) { (void)e; }

static void *mem;
static uint32_t memsz;
static void reset(float w, float h) {
    Clay_SetCurrentContext(NULL);
    Clay_Initialize(Clay_CreateArenaWithCapacityAndMemory(memsz, mem), (Clay_Dimensions){ w, h }, (Clay_ErrorHandler){ err, 0 });
    Clay_SetMeasureTextFunction(measure, 0);
}

#define CHECK(name, cond, ...) do { if (cond) { passes++; printf("PASS %s\n", name); } \
    else { failures++; printf("FAIL %s: ", name); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int box_is(Clay_BoundingBox b, float x, float y, float w, float h) {
    return fabsf(b.x - x) < 0.01f && fabsf(b.y - y) < 0.01f && fabsf(b.width - w) < 0.01f && fabsf(b.height - h) < 0.01f;
}
static Clay_BoundingBox box_of(const char *s) {
    Clay_String str = { .isStaticallyAllocated = true, .length = (int32_t)strlen(s), .chars = s };
    return Clay_GetElementData(Clay_GetElementId(str)).boundingBox;
}

static void test_padding_fixed(void) {
    reset(400, 300);
    Clay_BeginLayout();
    CLAY(CLAY_ID("outer"), { .layout = { .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(50) }, .padding = CLAY_PADDING_ALL(10) },
                             .backgroundColor = { 1, 2, 3, 255 } }) {
        CLAY(CLAY_ID("inner"), { .layout = { .sizing = { CLAY_SIZING_FIXED(30), CLAY_SIZING_FIXED(20) } }, .backgroundColor = { 4, 5, 6, 255 } }) {}
    }
    Clay_RenderCommandArray cmds = Clay_EndLayout(0);
    Clay_BoundingBox o = box_of("outer"), i = box_of("inner");
    CHECK("padding_fixed.outer", box_is(o, 0, 0, 100, 50), "outer=%g,%g,%g,%g", o.x, o.y, o.width, o.height);
    CHECK("padding_fixed.inner", box_is(i, 10, 10, 30, 20), "inner=%g,%g,%g,%g", i.x, i.y, i.width, i.height);
    CHECK("padding_fixed.commands", cmds.length == 2 && cmds.internalArray[0].commandType == CLAY_RENDER_COMMAND_TYPE_RECTANGLE
          && cmds.internalArray[1].renderData.rectangle.backgroundColor.g == 5, "len=%d", cmds.length);
}

static void test_grow_gap(void) {
    reset(400, 300);
    Clay_BeginLayout();
    CLAY(CLAY_ID("row"), { .layout = { .sizing = { CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(40) }, .childGap = 10 } }) {
        CLAY(CLAY_ID("a"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } } }) {}
        CLAY(CLAY_ID("b"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } } }) {}
    }
    Clay_EndLayout(0);
    Clay_BoundingBox a = box_of("a"), b = box_of("b");
    CHECK("grow_gap.a", box_is(a, 0, 0, 95, 40), "a=%g,%g,%g,%g", a.x, a.y, a.width, a.height);
    CHECK("grow_gap.b", box_is(b, 105, 0, 95, 40), "b=%g,%g,%g,%g", b.x, b.y, b.width, b.height);
}

static void test_percent_column_center(void) {
    reset(400, 300);
    Clay_BeginLayout();
    CLAY(CLAY_ID("col"), { .layout = { .sizing = { CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(100) }, .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                       .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_TOP } } }) {
        CLAY(CLAY_ID("half"), { .layout = { .sizing = { CLAY_SIZING_PERCENT(0.5f), CLAY_SIZING_FIXED(10) } } }) {}
        CLAY(CLAY_ID("quarter"), { .layout = { .sizing = { CLAY_SIZING_PERCENT(0.25f), CLAY_SIZING_FIXED(10) } } }) {}
    }
    Clay_EndLayout(0);
    Clay_BoundingBox h = box_of("half"), q = box_of("quarter");
    CHECK("percent.half", box_is(h, 50, 0, 100, 10), "half=%g,%g,%g,%g", h.x, h.y, h.width, h.height);
    CHECK("percent.quarter", box_is(q, 75, 10, 50, 10), "quarter=%g,%g,%g,%g", q.x, q.y, q.width, q.height);
}

static int text_lines(Clay_RenderCommandArray cmds, char out[][32], int max) {
    int n = 0;
    for (int32_t i = 0; i < cmds.length; i++) {
        Clay_RenderCommand *c = &cmds.internalArray[i];
        if (c->commandType != CLAY_RENDER_COMMAND_TYPE_TEXT || n >= max) continue;
        int32_t l = c->renderData.text.stringContents.length;
        if (l > 31) l = 31;
        memcpy(out[n], c->renderData.text.stringContents.chars, (size_t)l);
        out[n][l] = 0;
        n++;
    }
    return n;
}

static void test_word_wrap(void) {
    reset(400, 300);
    Clay_BeginLayout();
    CLAY(CLAY_ID("box"), { .layout = { .sizing = { CLAY_SIZING_FIXED(55), CLAY_SIZING_FIT(0) }, .layoutDirection = CLAY_TOP_TO_BOTTOM } }) {
        CLAY_TEXT(CLAY_STRING("aa bb cc dddddd"), CLAY_TEXT_CONFIG({ .fontSize = 16 }));
    }
    Clay_RenderCommandArray cmds = Clay_EndLayout(0);
    char lines[8][32];
    int n = text_lines(cmds, lines, 8);
    CHECK("word_wrap.lines", n == 3 && !strcmp(lines[0], "aa bb") && !strcmp(lines[1], "cc") && !strcmp(lines[2], "dddddd"),
          "n=%d [%s|%s|%s]", n, n > 0 ? lines[0] : "", n > 1 ? lines[1] : "", n > 2 ? lines[2] : "");
    Clay_BoundingBox b = box_of("box");
    CHECK("word_wrap.fit_height", box_is(b, 0, 0, 55, 60), "box=%g,%g,%g,%g", b.x, b.y, b.width, b.height);
}

static void test_newlines(void) {
    reset(400, 300);
    Clay_BeginLayout();
    CLAY(CLAY_ID("nl"), { .layout = { .sizing = { CLAY_SIZING_FIXED(300), CLAY_SIZING_FIT(0) } } }) {
        CLAY_TEXT(CLAY_STRING("one\ntwo words"), CLAY_TEXT_CONFIG({ .fontSize = 16, .wrapMode = CLAY_TEXT_WRAP_NEWLINES }));
    }
    Clay_RenderCommandArray cmds = Clay_EndLayout(0);
    char lines[8][32];
    int n = text_lines(cmds, lines, 8);
    CHECK("newlines.lines", n == 2 && !strcmp(lines[0], "one") && !strcmp(lines[1], "two words"),
          "n=%d [%s|%s]", n, n > 0 ? lines[0] : "", n > 1 ? lines[1] : "");
    Clay_BoundingBox b = box_of("nl");
    CHECK("newlines.height", fabsf(b.height - 40) < 0.01f, "h=%g", b.height);
}

static void test_pointer_hover(void) {
    reset(400, 300);
    for (int frame = 0; frame < 2; frame++) {
        Clay_SetPointerState((Clay_Vector2){ 60, 15 }, false);
        Clay_BeginLayout();
        CLAY(CLAY_ID("left"), { .layout = { .sizing = { CLAY_SIZING_FIXED(50), CLAY_SIZING_FIXED(30) } } }) {}
        CLAY(CLAY_ID("right"), { .layout = { .sizing = { CLAY_SIZING_FIXED(50), CLAY_SIZING_FIXED(30) } } }) {}
        Clay_EndLayout(0);
    }
    Clay_SetPointerState((Clay_Vector2){ 60, 15 }, false);
    CHECK("pointer.right", Clay_PointerOver(Clay_GetElementId(CLAY_STRING("right"))), "not over right");
    CHECK("pointer.left", !Clay_PointerOver(Clay_GetElementId(CLAY_STRING("left"))), "over left");
}

static void test_floating(void) {
    reset(400, 300);
    Clay_BeginLayout();
    CLAY(CLAY_ID("anchor"), { .layout = { .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(100) } } }) {
        CLAY(CLAY_ID("float"), { .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(10) } },
                                 .floating = { .attachTo = CLAY_ATTACH_TO_PARENT, .offset = { 5, 7 },
                                               .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_RIGHT_BOTTOM } } }) {}
    }
    Clay_EndLayout(0);
    Clay_BoundingBox f = box_of("float");
    CHECK("floating.box", box_is(f, 105, 107, 20, 10), "float=%g,%g,%g,%g", f.x, f.y, f.width, f.height);
}

int main(void) {
    memsz = Clay_MinMemorySize();
    mem = malloc(memsz);
    test_padding_fixed();
    test_grow_gap();
    test_percent_column_center();
    test_word_wrap();
    test_newlines();
    test_pointer_hover();
    test_floating();
    printf("passed=%d failed=%d\n", passes, failures);
    free(mem);
    return failures;
}
