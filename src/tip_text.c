#include "tip_text.h"

static const char *const TEXTS[TIP_COUNT] = {
#define TIP(id, text) [id] = text,
#include "tips.def"
#undef TIP
};

const char *tip_text(TipId id) {
    if (id <= TIP_NONE || id >= TIP_COUNT || !TEXTS[id]) return "";
    return TEXTS[id];
}
