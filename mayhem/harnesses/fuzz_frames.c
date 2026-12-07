// fuzz_frames: clay multi-frame interaction — Clay_SetPointerState, Clay_UpdateScrollContainers,
// Clay_SetLayoutDimensions, Clay_SetDebugModeEnabled, the hover/pointer/element/scroll queries,
// transitions (Clay_EaseOut enter/exit) and the debug view, over up to 16 frames.
//
// Input: 1 header byte (shape variant), then per frame 14 bytes: pointer x/y, pointer down, scroll
// delta x/y, drag scrolling, delta time, layout dimension change, debug toggle, and an element mask
// choosing which of the tree's elements exist this frame (so elements appear/disappear and the
// pointer is tested against elements missing from this frame's hash map). The rest is text content.
#include "clay_fuzz_common.h"

#define MAX_FRAMES 16

static uint32_t hover_sink;
static void on_hover(Clay_ElementId id, Clay_PointerData p, void *ud) {
    (void)ud;
    hover_sink += id.id + (uint32_t)p.state;
}

static Clay_ElementId eid(int k) { return Clay_GetElementIdWithIndex(CLAY_STRING("frame-el"), (uint32_t)k); }

static Clay_TransitionElementConfig transition(uint8_t v) {
    return (Clay_TransitionElementConfig){
        .handler = Clay_EaseOut,
        .duration = 0.05f + (float)(v & 7) / 16.0f,
        .properties = (v & 8) ? CLAY_TRANSITION_PROPERTY_BOUNDING_BOX : (CLAY_TRANSITION_PROPERTY_BACKGROUND_COLOR | CLAY_TRANSITION_PROPERTY_BORDER),
        .interactionHandling = (Clay_TransitionInteractionHandlingType)((v >> 4) & 1),
        .enter = { .trigger = (Clay_TransitionEnterTriggerType)((v >> 5) & 1) },
        .exit = { .trigger = (Clay_TransitionExitTriggerType)((v >> 6) & 1), .siblingOrdering = (Clay_ExitTransitionSiblingOrdering)((v >> 6) % 3) },
    };
}

static void build(uint8_t shape, uint16_t mask, Clay_String text) {
    Clay_TextElementConfig tc = { .fontSize = (uint16_t)(10 + (shape & 7)), .wrapMode = (Clay_TextElementConfigWrapMode)((shape >> 3) % 3) };
    Clay__OpenElementWithId(eid(0));
    Clay__ConfigureOpenElement((Clay_ElementDeclaration){
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }, .padding = { 4, 4, 4, 4 }, .childGap = 2,
                    .layoutDirection = (shape & 0x40) ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM },
        .backgroundColor = { 10, 10, 10, 255 },
    });
    Clay_OnHover(on_hover, NULL);
    if (mask & 1) {  // vertical+horizontal scroll container with content larger than itself
        Clay__OpenElementWithId(eid(1));
        Clay__ConfigureOpenElement((Clay_ElementDeclaration){
            .layout = { .sizing = { CLAY_SIZING_FIXED(120), CLAY_SIZING_FIXED(80) }, .layoutDirection = CLAY_TOP_TO_BOTTOM },
            .clip = { .horizontal = (shape & 0x80) != 0, .vertical = true, .childOffset = Clay_GetScrollOffset() },
            .border = { .color = { 200, 0, 0, 255 }, .width = { 1, 1, 1, 1, 1 } },
        });
        for (int i = 0; i < 4; i++) {
            if (!(mask & (2 << i))) continue;
            Clay__OpenElementWithId(eid(2 + i));
            Clay__ConfigureOpenElement((Clay_ElementDeclaration){
                .layout = { .sizing = { CLAY_SIZING_FIXED(160), CLAY_SIZING_FIT(30) } },
                .backgroundColor = { (float)(i * 50), 100, 100, 255 },
                .transition = (mask & 0x400) ? transition((uint8_t)(shape + i)) : (Clay_TransitionElementConfig){ 0 },
            });
            Clay_OnHover(on_hover, NULL);
            if (Clay_Hovered()) hover_sink++;
            Clay__OpenTextElement(text, tc);
            Clay__CloseElement();
        }
        Clay__CloseElement();
    }
    if (mask & 0x20) {  // floating element attached to a pool element that may or may not exist
        Clay__OpenElementWithId(eid(6));
        Clay__ConfigureOpenElement((Clay_ElementDeclaration){
            .layout = { .sizing = { CLAY_SIZING_FIT(10), CLAY_SIZING_FIT(10) } },
            .floating = { .attachTo = (mask & 0x40) ? CLAY_ATTACH_TO_ELEMENT_WITH_ID : CLAY_ATTACH_TO_PARENT,
                          .parentId = eid(2 + ((mask >> 8) & 3)).id,
                          .clipTo = (Clay_FloatingClipToElement)((mask >> 7) & 1),
                          .zIndex = 5,
                          .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_RIGHT_BOTTOM },
                          .pointerCaptureMode = (Clay_PointerCaptureMode)((shape >> 5) & 1) },
            .transition = (mask & 0x800) ? transition(shape) : (Clay_TransitionElementConfig){ 0 },
        });
        Clay__OpenTextElement(text, tc);
        Clay__CloseElement();
    }
    if (mask & 0x1000) {
        Clay__OpenElementWithId(eid(7));
        Clay__ConfigureOpenElement((Clay_ElementDeclaration){
            .layout = { .sizing = { CLAY_SIZING_PERCENT(0.5f), CLAY_SIZING_GROW(0) } },
            .aspectRatio = { 1.5f },
            .clip = { .horizontal = true, .childOffset = Clay_GetScrollOffset() },
        });
        Clay__OpenTextElement(text, tc);
        Clay__CloseElement();
    }
    Clay__CloseElement();
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    fz_reader r = { data, size };
    uint8_t shape = fz_u8(&r);
    size_t frameBytes = 14;
    int frames = (int)(r.n / frameBytes);
    if (frames > MAX_FRAMES) frames = MAX_FRAMES;
    if (frames < 1) frames = 1;
    const uint8_t *fp = r.p;
    size_t used = (size_t)frames * frameBytes < r.n ? (size_t)frames * frameBytes : r.n;
    char *owned;
    Clay_String text = fz_string(r.p + used, r.n - used, &owned);
    fz_reader fr = { fp, used };

    Clay_Dimensions dims = { 640, 480 };
    fz_reset(dims);
    for (int f = 0; f < frames; f++) {
        Clay_Vector2 ptr = { fz_float(&fr, 2000.0f), fz_float(&fr, 2000.0f) };
        uint8_t btn = fz_u8(&fr);
        Clay_Vector2 scroll = { fz_float(&fr, 500.0f), fz_float(&fr, 500.0f) };
        float dt = (float)fz_u8(&fr) / 128.0f;
        uint8_t dimc = fz_u8(&fr);
        uint16_t mask = fz_u16(&fr);
        if (dimc & 1) {
            dims = (Clay_Dimensions){ (float)(dimc >> 1) * 10.0f, (float)(btn >> 2) * 10.0f };
            Clay_SetLayoutDimensions(dims);
        }
        if (btn & 2) Clay_SetDebugModeEnabled(!Clay_IsDebugModeEnabled());
        Clay_SetPointerState(ptr, (btn & 1) != 0);
        Clay_UpdateScrollContainers((mask & 0x2000) != 0, scroll, dt);
        Clay_BeginLayout();
        build(shape, mask, text);
        fz_walk(Clay_EndLayout(dt));
        for (int k = 0; k < 8; k++) {
            Clay_ElementId id = eid(k);
            if (Clay_PointerOver(id)) hover_sink++;
            Clay_ElementData ed = Clay_GetElementData(id);
            Clay_ScrollContainerData sd = Clay_GetScrollContainerData(id);
            if (ed.found) hover_sink += fz_fbits(ed.boundingBox.width);
            if (sd.found && sd.scrollPosition) hover_sink += fz_fbits(sd.scrollPosition->y);
        }
        Clay_ElementIdArray over = Clay_GetPointerOverIds();
        for (int32_t i = 0; i < over.length; i++) hover_sink += over.internalArray[i].id;
    }
    free(owned);
    return 0;
}
