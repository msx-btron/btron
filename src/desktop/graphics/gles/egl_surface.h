#ifndef BTRON_EGL_SURFACE_H
#define BTRON_EGL_SURFACE_H

#include <btron/wnd.h>
#include <btron/dp.h>
#include "gl_dispatch.h"

typedef struct {
    WND    *wnd;
    int     width;
    int     height;
    COLOR  *pixels;
    void   *gl_ctx;

    GL_BACKEND backend;
    unsigned char layer_home;

    uint32_t fps_frames;
    uint32_t fps_win_us;
    uint32_t fps_shown;
    uint32_t fps_open;
    uint32_t fps_dead;
    char     fps_base[64];
    char     fps_last[64];
} EGL_SURFACE;

#define EGL_LIVE_TINYGL_W  280
#define EGL_LIVE_TINYGL_H  180
#define EGL_LIVE_EEGS_W    320
#define EGL_LIVE_EEGS_H    220

/* Bind or create GL surface for window */
EGL_SURFACE* egl_create_window_surface(WND *wnd);
void         egl_make_current(EGL_SURFACE *surf);
void         egl_surface_resize(EGL_SURFACE *surf, int width, int height);
void         egl_swap_buffers(EGL_SURFACE *surf);
void         egl_destroy_surface(EGL_SURFACE *surf);

void         egl_surface_apply_live_backend(EGL_SURFACE *surf);

#endif /* BTRON_EGL_SURFACE_H */
