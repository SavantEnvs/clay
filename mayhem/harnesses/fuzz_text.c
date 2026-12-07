// fuzz_text: clay text layout — CLAY_TEXT (Clay__OpenTextElement) + Clay_EndLayout.
//
// Input: 12 header bytes (container sizing, font size, letter spacing, line height, wrap mode,
// alignment, element count, frame count), the rest is text. The text is split into up to three
// text elements laid out in a fixed/fit/grow container; this exercises the measure-text word cache
// (Clay__MeasureTextCached) and the word/newline wrapping in Clay__CalculateFinalLayout. Laying the
// same text out over two frames also exercises the cache-hit path.
#include "clay_fuzz_common.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    fz_reader r = { data, size };
    float lw = fz_ufloat(&r, 4000.0f);
    float lh = fz_ufloat(&r, 4000.0f);
    uint8_t sizing = fz_u8(&r);
    uint16_t fontSize = fz_u8(&r);
    uint16_t letterSpacing = fz_u8(&r) & 0x0f;
    uint16_t lineHeight = fz_u8(&r);
    uint8_t modes = fz_u8(&r);
    uint8_t counts = fz_u8(&r);
    float cw = fz_ufloat(&r, 4000.0f);

    char *owned;
    Clay_String all = fz_string(r.p, r.n, &owned);
    int nElems = 1 + (counts & 3) % 3;
    int frames = 1 + ((counts >> 2) & 1);

    fz_reset((Clay_Dimensions){ lw, lh });
    for (int f = 0; f < frames; f++) {
        Clay_BeginLayout();
        Clay_SizingAxis wAxis;
        switch (sizing & 3) {
            case 0: wAxis = CLAY_SIZING_FIXED(cw); break;
            case 1: wAxis = CLAY_SIZING_FIT(0, cw); break;
            case 2: wAxis = CLAY_SIZING_GROW(0); break;
            default: wAxis = CLAY_SIZING_PERCENT((float)((sizing >> 4) & 0xf) / 15.0f); break;
        }
        Clay__OpenElementWithId(Clay_GetElementId(CLAY_STRING("text-root")));
        Clay__ConfigureOpenElement((Clay_ElementDeclaration){
            .layout = {
                .sizing = { .width = wAxis, .height = CLAY_SIZING_GROW(0) },
                .padding = { sizing >> 5, sizing >> 5, 1, 1 },
                .childGap = (uint16_t)((sizing >> 2) & 7),
                .layoutDirection = (sizing & 4) ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT,
            },
            .clip = { .horizontal = (sizing & 8) != 0, .vertical = (sizing & 8) != 0 },
        });
        int32_t off = 0;
        for (int i = 0; i < nElems; i++) {
            int32_t len = (i == nElems - 1) ? all.length - off : (all.length - off) / (nElems - i);
            Clay_String part = { .isStaticallyAllocated = false, .length = len, .chars = all.chars + off };
            off += len;
            uint8_t m = (uint8_t)(modes >> (i * 2));
            Clay__OpenTextElement(part, (Clay_TextElementConfig){
                .fontId = (uint16_t)i,
                .fontSize = fontSize,
                .letterSpacing = letterSpacing,
                .lineHeight = lineHeight,
                .wrapMode = (Clay_TextElementConfigWrapMode)((m & 3) % 3),
                .textAlignment = (Clay_TextAlignment)(((m >> 6) & 3) % 3),
            });
        }
        Clay__CloseElement();
        fz_walk(Clay_EndLayout(0.016f));
    }
    free(owned);
    return 0;
}
