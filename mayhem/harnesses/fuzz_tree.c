// fuzz_tree: clay element declaration tree — CLAY() (Clay__OpenElement[WithId] /
// Clay__ConfigureOpenElement / Clay__CloseElement) + Clay__OpenTextElement + Clay_EndLayout.
//
// Input: a 6-byte header (layout dimensions, culling, frame count) then a byte-coded program:
//   op%4 == 0/3  open an element (id from a pool of 8 names, or anonymous) and configure it from the
//                following bytes: sizing, padding, gap, alignment, direction, colours, corner radius,
//                aspect ratio, image/custom, floating (attachTo parent/id/root, clipTo, zIndex, offsets),
//                clip, border, transition;
//   op%4 == 1    a text element (length byte + bytes + config byte);
//   op%4 == 2    close the open element.
// Depth is capped; unclosed elements are closed at the end so opens and closes balance.
// The same program is laid out once or twice (the second frame reuses the hash map).
#include "clay_fuzz_common.h"

#define MAX_DEPTH 40
#define MAX_OPS 700

static Clay_SizingAxis decode_axis(fz_reader *r) {
    uint8_t t = fz_u8(r);
    float a = fz_ufloat(r, 2000.0f);
    switch (t & 3) {
        case 0: return CLAY_SIZING_FIT(0, (t & 4) ? a : 0);
        case 1: return CLAY_SIZING_GROW(0, (t & 4) ? a : 0);
        case 2: return CLAY_SIZING_PERCENT((float)(t >> 2) / 50.0f);  // up to 1.26: >1 is an error path
        default: return CLAY_SIZING_FIXED(a);
    }
}

static Clay_Color decode_color(fz_reader *r) {
    uint8_t c = fz_u8(r);
    return (Clay_Color){ (float)(c & 3) * 85, (float)((c >> 2) & 3) * 85, (float)((c >> 4) & 3) * 85, (float)(c >> 6) * 85 };
}

static Clay_ElementId pool_id(uint8_t k) {
    return Clay_GetElementIdWithIndex(CLAY_STRING("fuzz-element"), k & 7);
}

static void decode_declaration(fz_reader *r, Clay_ElementDeclaration *d) {
    memset(d, 0, sizeof(*d));
    uint8_t present = fz_u8(r);
    d->layout.sizing.width = decode_axis(r);
    d->layout.sizing.height = decode_axis(r);
    uint8_t lay = fz_u8(r);
    d->layout.layoutDirection = (lay & 1) ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT;
    d->layout.childAlignment.x = (Clay_LayoutAlignmentX)(((lay >> 1) & 3) % 3);
    d->layout.childAlignment.y = (Clay_LayoutAlignmentY)(((lay >> 3) & 3) % 3);
    d->layout.childGap = (uint16_t)(lay >> 5);
    uint8_t pad = fz_u8(r);
    d->layout.padding = (Clay_Padding){ pad & 3, (pad >> 2) & 3, (pad >> 4) & 3, pad >> 6 };
    d->backgroundColor = decode_color(r);
    if (present & 0x01) {
        uint8_t cr = fz_u8(r);
        d->cornerRadius = (Clay_CornerRadius){ (float)(cr & 0xf), (float)(cr >> 4), (float)(cr & 7), (float)(cr >> 5) };
        d->overlayColor = decode_color(r);
    }
    if (present & 0x02) d->aspectRatio.aspectRatio = (float)fz_u8(r) / 32.0f;
    if (present & 0x04) {
        uint8_t k = fz_u8(r);
        if (k & 1) d->image.imageData = (void *)(uintptr_t)0x1000;
        if (k & 2) d->custom.customData = (void *)(uintptr_t)0x2000;
    }
    if (present & 0x08) {
        uint8_t f = fz_u8(r);
        uint8_t ap = fz_u8(r);
        d->floating.attachTo = (Clay_FloatingAttachToElement)(f & 3);
        d->floating.clipTo = (Clay_FloatingClipToElement)((f >> 2) & 1);
        d->floating.pointerCaptureMode = (Clay_PointerCaptureMode)((f >> 3) & 1);
        d->floating.zIndex = (int16_t)((int8_t)fz_u8(r));
        d->floating.parentId = pool_id(f >> 4).id ^ ((f & 0x80) ? 1u : 0u);  // hit or miss the pool
        d->floating.attachPoints.element = (Clay_FloatingAttachPointType)((ap & 0xf) % 9);
        d->floating.attachPoints.parent = (Clay_FloatingAttachPointType)((ap >> 4) % 9);
        d->floating.offset = (Clay_Vector2){ fz_float(r, 2000.0f), fz_float(r, 2000.0f) };
        d->floating.expand = (Clay_Dimensions){ (float)(fz_u8(r) & 31), (float)(fz_u8(r) & 31) };
    }
    if (present & 0x10) {
        uint8_t c = fz_u8(r);
        d->clip.horizontal = c & 1;
        d->clip.vertical = (c >> 1) & 1;
        d->clip.childOffset = (Clay_Vector2){ fz_float(r, 2000.0f), fz_float(r, 2000.0f) };
    }
    if (present & 0x20) {
        uint8_t b = fz_u8(r);
        uint8_t b2 = fz_u8(r);
        d->border.color = decode_color(r);
        d->border.width = (Clay_BorderWidth){ b & 3, (b >> 2) & 3, (b >> 4) & 3, b >> 6, b2 & 7 };
    }
    if (present & 0x40) {
        uint8_t t = fz_u8(r);
        d->transition.handler = Clay_EaseOut;
        d->transition.duration = (float)(t & 0xf) / 8.0f;
        d->transition.properties = (Clay_TransitionProperty)(fz_u16(r) & 0x1ff);
        d->transition.interactionHandling = (Clay_TransitionInteractionHandlingType)((t >> 4) & 1);
        d->transition.enter.trigger = (Clay_TransitionEnterTriggerType)((t >> 5) & 1);
        d->transition.exit.trigger = (Clay_TransitionExitTriggerType)((t >> 6) & 1);
        d->transition.exit.siblingOrdering = (Clay_ExitTransitionSiblingOrdering)(fz_u8(r) % 3);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    fz_reader hdr = { data, size };
    float lw = fz_ufloat(&hdr, 4000.0f);
    float lh = fz_ufloat(&hdr, 4000.0f);
    uint8_t flags = fz_u8(&hdr);
    fz_u8(&hdr);
    char *owned;
    Clay_String all = fz_string(hdr.p, hdr.n, &owned);  // program bytes; text elements slice into it
    const uint8_t *prog = (const uint8_t *)all.chars;

    fz_reset((Clay_Dimensions){ lw, lh });
    Clay_SetCullingEnabled((flags & 1) != 0);
    int frames = 1 + ((flags >> 1) & 1);
    for (int f = 0; f < frames; f++) {
        fz_reader r = { prog, (size_t)all.length };
        int depth = 0, ops = 0;
        Clay_BeginLayout();
        while (r.n > 0 && ops++ < MAX_OPS) {
            uint8_t op = fz_u8(&r);
            switch (op & 3) {
                case 0:
                case 3: {
                    if (depth >= MAX_DEPTH) break;
                    if (op & 4) Clay__OpenElementWithId(pool_id(op >> 3));
                    else Clay__OpenElement();
                    Clay_ElementDeclaration d;
                    decode_declaration(&r, &d);
                    Clay__ConfigureOpenElement(d);
                    depth++;
                    break;
                }
                case 1: {
                    size_t len = fz_u8(&r);
                    uint8_t cfg = fz_u8(&r);
                    if (len > r.n) len = r.n;
                    Clay_String s = { .isStaticallyAllocated = false, .length = (int32_t)len, .chars = (const char *)r.p };
                    r.p += len;
                    r.n -= len;
                    Clay__OpenTextElement(s, (Clay_TextElementConfig){
                        .fontId = (uint16_t)(cfg & 3),
                        .fontSize = (uint16_t)(8 + (cfg & 0x18)),
                        .letterSpacing = (uint16_t)((cfg >> 5) & 1),
                        .lineHeight = (uint16_t)((cfg & 0x40) ? 20 : 0),
                        .wrapMode = (Clay_TextElementConfigWrapMode)((op >> 2) % 3),
                        .textAlignment = (Clay_TextAlignment)((op >> 4) % 3),
                    });
                    break;
                }
                case 2:
                    if (depth > 0) {
                        Clay__CloseElement();
                        depth--;
                    }
                    break;
            }
        }
        while (depth-- > 0) Clay__CloseElement();
        fz_walk(Clay_EndLayout(0.016f));
    }
    free(owned);
    return 0;
}
