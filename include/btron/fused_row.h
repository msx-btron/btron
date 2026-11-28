#ifndef _BTRON_FUSED_ROW_H_
#define _BTRON_FUSED_ROW_H_

#include <btron/types.h>
#include <btron/fast_blit.h>

#ifndef BTRON_ROW_TRANSPARENT
#define BTRON_ROW_TRANSPARENT 0x00000000u
#endif

#ifndef BTRON_ROW_FUSE_GROUP
#define BTRON_ROW_FUSE_GROUP 16
#endif

static inline void btron_row_copy_fused(COLOR *dst, const COLOR *src, int span)
{
    int i = 0;

    for (; i + (BTRON_ROW_FUSE_GROUP - 1) < span; i += BTRON_ROW_FUSE_GROUP) {
        COLOR w[BTRON_ROW_FUSE_GROUP];
        int dirty = 0;

        for (int k = 0; k < BTRON_ROW_FUSE_GROUP; k++) w[k] = src[i + k];
        for (int k = 0; k < BTRON_ROW_FUSE_GROUP; k++) {
            dirty |= (w[k] == BTRON_ROW_TRANSPARENT);
        }
        if (!dirty) {
            for (int k = 0; k < BTRON_ROW_FUSE_GROUP; k++) dst[i + k] = w[k];
        } else {
            for (int k = 0; k < BTRON_ROW_FUSE_GROUP; k++) {
                if (w[k] != BTRON_ROW_TRANSPARENT) dst[i + k] = w[k];
            }
        }
    }
    for (; i < span; i++) {
        if (src[i] != BTRON_ROW_TRANSPARENT) dst[i] = src[i];
    }
}

static inline void btron_row_copy_twopass(COLOR *dst, const COLOR *src, int span)
{
    int opaque = 1;

    for (int cx = 0; cx < span; cx++) {
        if (src[cx] == BTRON_ROW_TRANSPARENT) {
            opaque = 0;
            break;
        }
    }
    if (opaque) {
        btron_row_blit(dst, src, (size_t)span * sizeof(COLOR));
    } else {
        for (int cx = 0; cx < span; cx++) {
            if (src[cx] != BTRON_ROW_TRANSPARENT) dst[cx] = src[cx];
        }
    }
}

/* The rule as one call, with the port's measured shape behind it. */
static inline void btron_row_copy_skip_zero(COLOR *dst, const COLOR *src, int span)
{
#if defined(BTRON_PS2_TARGET)
    btron_row_copy_fused(dst, src, span);
#else
    btron_row_copy_twopass(dst, src, span);
#endif
}

#endif /* _BTRON_FUSED_ROW_H_ */
