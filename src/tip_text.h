/* The names of the hover-help texts. The texts themselves are in tips.def: that is the file to read and edit. */
#ifndef TIP_TEXT_H
#define TIP_TEXT_H

typedef enum {
    TIP_NONE = 0,
#define TIP(id, text) id,
#include "tips.def"
#undef TIP
    TIP_COUNT
} TipId;

/* The text for an id ("" for TIP_NONE or an id out of range). Never NULL. */
const char *tip_text(TipId id);

#endif
