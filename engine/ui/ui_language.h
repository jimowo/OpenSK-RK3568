#pragma once
#ifdef OSK_BANANA
#include <stdlib.h>
#include "core/letters.h"
/* Only our localized data pack supplies all the extra labels used here. */
static inline int ui_zh_hans(void) {
    const char *v = getenv("OSK_ZH");
    return v && v[0] == '1' && !v[1] && osk_letters_there();
}
#else
static inline int ui_zh_hans(void) { return 0; }
#endif
