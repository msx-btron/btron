#include "egl_surface.h"
#include "gl_dispatch.h"
#include "gl_backend_choice.h"
#include "backend_virgl.h"
#if defined(BTRON_GL_BACKEND_TINYGL)
#include "backend_tinygl.h"
#include "backend_v3d.h"
#endif
#include <btron/btron.h>
#include <btron/dp.h>        /* btron_render_perf_us(), the overlay's clock */
#include <stdlib.h>
#include <string.h>
#if defined(BTRON_PS2_TARGET)
#include "../../../drivers/playstation2/ps2_gs_tex.h"
#include "../eegs/eegs_present.h"
#endif

extern void uart_puts_raw(const char *s);

#ifndef BTRON_GL_FPS_OVERLAY
#define BTRON_GL_FPS_OVERLAY 1
#endif

#if BTRON_GL_FPS_OVERLAY

static int fps_streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == *b;
}

static void fps_copy_base(EGL_SURFACE *surf, const char *title)
{
    int i = 0;
    for (; i < 63 && title[i]; i++) surf->fps_base[i] = title[i];
    surf->fps_base[i] = '\0';
}

static void fps_overlay_tick(EGL_SURFACE *surf)
{
    WND      *wnd = surf->wnd;
    if (!wnd || surf->fps_dead) return;

    uint32_t now = btron_render_perf_us();

    if (!surf->fps_open) {
        surf->fps_open   = 1u;
        surf->fps_last[0] = '\0';
        fps_copy_base(surf, wnd->title);
        surf->fps_win_us = now;
    } else if (!fps_streq(wnd->title,
                         surf->fps_last[0] ? surf->fps_last : surf->fps_base)) {

        fps_copy_base(surf, wnd->title);
        surf->fps_last[0] = '\0';
        surf->fps_win_us  = now;
        surf->fps_frames  = 0u;
    }
    surf->fps_frames++;

    uint32_t elapsed = now - surf->fps_win_us;
    if (elapsed < 250000u && surf->fps_frames < 30u) return;

    if (elapsed == 0u) {
        surf->fps_dead = 1u;
        return;
    }

    uint32_t ms = elapsed / 1000u;
    if (ms == 0u) ms = 1u;
    uint32_t fps = (surf->fps_frames * 1000u) / ms;
    if (fps > 999u) fps = 999u;
    surf->fps_shown  = fps;
    surf->fps_frames = 0u;
    surf->fps_win_us = now;

    char d[3];
    d[0] = (char)('0' + (fps / 100u) % 10u);
    d[1] = (char)('0' + (fps /  10u) % 10u);
    d[2] = (char)('0' +  fps          % 10u);
    if (d[0] == '0') d[0] = ' ';
    if (d[0] == ' ' && d[1] == '0') d[1] = ' ';

    char     t[64];
    int      n = 0;
    for (int i = 0; surf->fps_base[i] && n < 52; i++) t[n++] = surf->fps_base[i];
    t[n++] = ' '; t[n++] = ' ';
    t[n++] = d[0]; t[n++] = d[1]; t[n++] = d[2];
    t[n++] = ' ';
    t[n++] = 'F'; t[n++] = 'P'; t[n++] = 'S';
    t[n]   = '\0';

    wnd_set_title(wnd, t);

    int i = 0;
    for (; i < 63 && t[i]; i++) surf->fps_last[i] = t[i];
    surf->fps_last[i] = '\0';
}
#endif /* BTRON_GL_FPS_OVERLAY */

static void egl_wnd_gl_bind(WND *wnd);

EGL_SURFACE* egl_create_window_surface(WND *wnd) {
    if (!wnd || !wnd->dev || !wnd->dev->pixels) {
        return NULL;
    }

    EGL_SURFACE *surf = (EGL_SURFACE *)calloc(1, sizeof(EGL_SURFACE));
    if (!surf) {
        return NULL;
    }

    surf->wnd = wnd;
    surf->width = wnd->dev->width;
    surf->height = wnd->dev->height;
    surf->pixels = wnd->dev->pixels;

    wnd->gl_surf = surf;
    wnd_set_gl_bind(egl_wnd_gl_bind);

    GL_BACKEND want = gl_backend_selected();
#if defined(BTRON_GL_BACKEND_TINYGL)
    if (want != GL_BACKEND_TINYGL && want != GL_BACKEND_EEGS && want != GL_BACKEND_V3D)
#endif
        virgl_backend_make_current(surf->width, surf->height, surf->pixels);
    gl_init(want, surf->width, surf->height, surf->pixels);

    surf->backend = gl_active_backend();

    egl_make_current(surf);
    return surf;
}

static GL_BACKEND egl_live_want(const EGL_SURFACE *surf, int w, int h)
{
    GL_BACKEND cur = surf->backend;
#if !defined(BTRON_GL_BACKEND_TINYGL)
    (void)w; (void)h;
    return cur;
#else
    if (gl_backend_selected() != GL_BACKEND_EEGS)
        return GL_BACKEND_TINYGL;
    if (!wnd_is_focused(surf->wnd))
        return GL_BACKEND_TINYGL;
    if (w < EGL_LIVE_TINYGL_W || h < EGL_LIVE_TINYGL_H)
        return GL_BACKEND_TINYGL;
    if (w >= EGL_LIVE_EEGS_W && h >= EGL_LIVE_EEGS_H)
        return GL_BACKEND_EEGS;
    return cur;
#endif
}

static void egl_live_log(GL_BACKEND b)
{
#if defined(BTRON_PS2_TARGET)
    uart_puts_raw("[GL] live ");
    uart_puts_raw(gl_backend_name(b));
    uart_puts_raw("\n");
#else
    (void)b;
#endif
}

static void egl_fps_restore_base(EGL_SURFACE *surf)
{
#if BTRON_GL_FPS_OVERLAY
    if (!surf || !surf->wnd || !surf->fps_open) return;
    surf->fps_frames = 0u;
    surf->fps_shown  = 0u;
    surf->fps_last[0] = '\0';
    wnd_set_title(surf->wnd, surf->fps_base);
#else
    (void)surf;
#endif
}

static void egl_yield_other_layer(WND *keep)
{
    WND *cur = wnd_gl_layer();
    EGL_SURFACE *held;
    if (!cur || cur == keep) return;
    held = (EGL_SURFACE *)cur->gl_surf;
    wnd_gl_layer_release(cur);
    if (held && held->backend == GL_BACKEND_EEGS) {
        held->backend = GL_BACKEND_TINYGL;
        held->layer_home = 0;
        egl_fps_restore_base(held);
        egl_live_log(GL_BACKEND_TINYGL);

        inval_wnd(cur);
#if defined(BTRON_PS2_TARGET)
        eegs_present_invalidate();
#endif
    }
}

#if defined(BTRON_PS2_TARGET)

static void egl_gs_tex_handoff(void)
{
    if (gs_tex_evict_all() == 0u) return;
    uart_puts_raw("[GL] gs tex evict\n");
}
#endif

void egl_surface_apply_live_backend(EGL_SURFACE *surf)
{
    GL_BACKEND want;
    WND *wnd;
    if (!surf || !surf->wnd || !surf->wnd->dev) return;
    wnd = surf->wnd;
    surf->pixels = wnd->dev->pixels;
    surf->width  = wnd->dev->width;
    surf->height = wnd->dev->height;
    want = egl_live_want(surf, surf->width, surf->height);
    if (want == GL_BACKEND_EEGS && want == surf->backend && surf->layer_home)
        return;
    if (want == surf->backend && want != GL_BACKEND_EEGS)
        return;
    if (want == GL_BACKEND_EEGS) {
        egl_yield_other_layer(wnd);
        if (!wnd_gl_layer_claim(wnd)) {
            surf->backend = GL_BACKEND_TINYGL;
            surf->layer_home = 0;
            gl_set_active_backend(surf->backend);
            return;
        }
        surf->backend = GL_BACKEND_EEGS;
        surf->layer_home = 1;
#if defined(BTRON_PS2_TARGET)
        egl_gs_tex_handoff();
#endif
    } else {
        wnd_gl_layer_release(wnd);
        surf->backend = GL_BACKEND_TINYGL;
        surf->layer_home = 0;
#if defined(BTRON_PS2_TARGET)
        eegs_present_invalidate();
#endif
    }
    gl_set_active_backend(surf->backend);
    egl_live_log(surf->backend);
}

void egl_make_current(EGL_SURFACE *surf) {
    if (!surf || !surf->wnd || !surf->wnd->dev) return;
    egl_surface_apply_live_backend(surf);
    surf->pixels = surf->wnd->dev->pixels;
    surf->width  = surf->wnd->dev->width;
    surf->height = surf->wnd->dev->height;
    gl_set_active_backend(surf->backend);
#if defined(BTRON_GL_BACKEND_TINYGL)
    if (surf->backend == GL_BACKEND_V3D) {
        v3d_backend_make_current(surf->width, surf->height, surf->pixels);
        tinygl_backend_make_current_ctx(&surf->gl_ctx, surf->width, surf->height,
                                        surf->pixels);
        return;
    }
    if (surf->backend == GL_BACKEND_TINYGL || surf->backend == GL_BACKEND_EEGS) {
        tinygl_backend_make_current_ctx(&surf->gl_ctx, surf->width, surf->height,
                                        surf->pixels);
        return;
    }
#endif
    virgl_backend_make_current_ctx(&surf->gl_ctx, surf->width, surf->height,
                                   surf->pixels);
}

static void egl_wnd_gl_bind(WND *wnd) {
    if (wnd && wnd->gl_surf) egl_make_current((EGL_SURFACE *)wnd->gl_surf);
}

void egl_surface_resize(EGL_SURFACE *surf, int width, int height) {
    if (!surf || !surf->wnd || !surf->wnd->dev) return;
    surf->width = width;
    surf->height = height;
    surf->pixels = surf->wnd->dev->pixels;

    egl_make_current(surf);
    gl_resize(width, height, surf->pixels);
}

void egl_swap_buffers(EGL_SURFACE *surf) {
    if (!surf) return;
    if (g_gl && g_gl->swap_buffers) {
        g_gl->swap_buffers();
    }
#if BTRON_GL_FPS_OVERLAY

    fps_overlay_tick(surf);
#endif

    if (surf->wnd && wnd_gl_scope_owner() != surf->wnd)
        inval_wnd(surf->wnd);
}

void egl_destroy_surface(EGL_SURFACE *surf) {
    if (!surf) return;

    if (surf->wnd && surf->wnd->gl_layer)
        wnd_gl_layer_release(surf->wnd);
    if (surf->wnd && surf->wnd->gl_surf == surf) surf->wnd->gl_surf = NULL;
#if defined(BTRON_GL_BACKEND_TINYGL)
    if (gl_tinygl_pipeline()) {
        if (surf->gl_ctx) {
            tinygl_backend_destroy_ctx(surf->gl_ctx);
            surf->gl_ctx = NULL;
        } else {
            gl_shutdown();
        }
        free(surf);
        return;
    }
#endif
    if (surf->gl_ctx) {
        virgl_backend_destroy_ctx(surf->gl_ctx);
        surf->gl_ctx = NULL;
    }
    free(surf);
}
