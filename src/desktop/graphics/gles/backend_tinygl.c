#include <btron/types.h>
#include <btron/dp.h>          /* COLOR typedef */
#include <btron/btron.h>       /* uart_puts_raw */
#include <btron/wnd.h>
#include <stdlib.h>
#include <string.h>

extern void uart_puts_raw(const char *s);

#define BTRON_GL_NO_MACRO_SHIMS 1
#include "backend_tinygl.h"

/* TinyGL internal headers */
#include "tinygl/zbuffer.h"
#include "tinygl/zgl.h"

/* TinyGL's own entry points that <graphics/gl.h> leaves undeclared. */
extern void glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
extern void glVertex2f(GLfloat x, GLfloat y);

#ifdef W
#undef W
#endif
#ifdef X
#undef X
#endif
#ifdef Y
#undef Y
#endif
#ifdef Z
#undef Z
#endif

/* ── TinyGL state ────────────────────────────────────────────────── */
static ZBuffer *s_zb        = NULL;
static void    *s_pixel_buf = NULL;
static int      s_width     = 0;
static int      s_height    = 0;

static int      s_surfaces  = 0;
static int      s_ctx_live  = 0; /* tinygl_context_t objects from make_current_ctx */

/* ── Forward declarations ─────────────────────────────────────────── */
static void   tgl_begin       (GLenum mode);
static void   tgl_end         (void);
static void   tgl_vertex3f    (GLfloat x, GLfloat y, GLfloat z);
static void   tgl_normal3f    (GLfloat x, GLfloat y, GLfloat z);
static void   tgl_color3f     (GLfloat r, GLfloat g, GLfloat b);
static void   tgl_color3fv    (const GLfloat *v);
static void   tgl_matrix_mode (GLenum mode);
static void   tgl_load_identity(void);
static void   tgl_push_matrix (void);
static void   tgl_pop_matrix  (void);
static void   tgl_rotate_f    (GLfloat a, GLfloat x, GLfloat y, GLfloat z);
static void   tgl_translate_f (GLfloat x, GLfloat y, GLfloat z);
static void   tgl_frustum     (double l, double r, double b,
                               double t, double n, double f);
static void   tgl_viewport    (GLint x, GLint y, GLsizei w, GLsizei h);
static void   tgl_clear       (GLbitfield mask);
static void   tgl_clear_color (GLfloat r, GLfloat g, GLfloat b, GLfloat a);
static void   tgl_enable      (GLenum cap);
static void   tgl_disable     (GLenum cap);
static void   tgl_shade_model (GLenum mode);
static void   tgl_light_fv    (GLenum light, GLenum pname, const GLfloat *p);
static void   tgl_material_fv (GLenum face,  GLenum pname, const GLfloat *p);
static GLuint tgl_gen_lists   (GLsizei range);
static void   tgl_new_list    (GLuint list, GLenum mode);
static void   tgl_end_list    (void);
static void   tgl_call_list   (GLuint list);
static void   tgl_tex_coord2f (GLfloat s, GLfloat t);
static void   tgl_tex_coord2fv(const GLfloat *v);
static void   tgl_gen_textures(GLsizei n, GLuint *textures);
static void   tgl_bind_texture(GLenum target, GLuint texture);
static void   tgl_tex_image_2d(GLenum target, GLint level, GLint components,
                               GLsizei width, GLsizei height, GLint border,
                               GLenum format, GLenum type, const void *pixels);
static void   tgl_tex_parameteri(GLenum target, GLenum pname, GLint param);
static void   tgl_blend_func   (GLenum src, GLenum dst);
static void   tgl_color4f      (GLfloat r, GLfloat g, GLfloat b, GLfloat a);
static void   tgl_vertex2f     (GLfloat x, GLfloat y);
static void   tgl_ortho        (double l, double r, double b,
                                double t, double n, double f);

/* ── Dispatch table ──────────────────────────────────────────────── */
gl_ops_t g_tinygl_ops = {
    .gl_begin        = tgl_begin,
    .gl_end          = tgl_end,
    .gl_vertex3f     = tgl_vertex3f,
    .gl_normal3f     = tgl_normal3f,
    .gl_color3f      = tgl_color3f,
    .gl_color3fv     = tgl_color3fv,
    .gl_matrix_mode  = tgl_matrix_mode,
    .gl_load_identity= tgl_load_identity,
    .gl_push_matrix  = tgl_push_matrix,
    .gl_pop_matrix   = tgl_pop_matrix,
    .gl_rotate_f     = tgl_rotate_f,
    .gl_translate_f  = tgl_translate_f,
    .gl_scale_f      = glScalef,
    .gl_frustum      = tgl_frustum,
    .gl_viewport     = tgl_viewport,
    .gl_clear        = tgl_clear,
    .gl_clear_color  = tgl_clear_color,
    .gl_enable       = tgl_enable,
    .gl_disable      = tgl_disable,
    .gl_shade_model  = tgl_shade_model,
    .gl_light_fv     = tgl_light_fv,
    .gl_material_fv  = tgl_material_fv,
    .gl_gen_lists    = tgl_gen_lists,
    .gl_new_list     = tgl_new_list,
    .gl_end_list     = tgl_end_list,
    .gl_call_list    = tgl_call_list,
    .gl_tex_coord2f  = tgl_tex_coord2f,
    .gl_tex_coord2fv = tgl_tex_coord2fv,
    .gl_gen_textures = tgl_gen_textures,
    .gl_bind_texture = tgl_bind_texture,
    .gl_tex_image_2d = tgl_tex_image_2d,
    .gl_tex_parameteri= tgl_tex_parameteri,

    .gl_blend_func   = tgl_blend_func,
    .gl_color4f      = tgl_color4f,
    .gl_vertex2f     = tgl_vertex2f,
    .gl_ortho        = tgl_ortho,
};

/* ── Init / resize / shutdown ────────────────────────────────────── */

static void s_stamp_surface_alpha(void) {
    if (!s_pixel_buf) return;
    COLOR *px = (COLOR *)s_pixel_buf;
    int    n  = s_width * s_height;
    for (int i = 0; i < n; i++) {
        px[i] |= 0xFF000000u;
    }
}

void tinygl_backend_init(int w, int h, void *pixel_buf) {

    if (s_zb) {
        s_surfaces++;
        uart_puts_raw("[GL] TinyGL: second window surface joins the one context -- textures and "
                      "lists kept, raster re-pointed\n");
        if (gl_current_context == &gl_ctx) {
            tinygl_backend_resize(w, h, pixel_buf);
        }
        return;
    }

    s_surfaces  = 1;
    s_width     = w;
    s_height    = h;
    s_pixel_buf = pixel_buf;

    /* Open TinyGL ZBuffer in RGBA 32-bit mode, using pixel_buf directly */
    s_zb = ZB_open(w, h, ZB_MODE_RGBA, pixel_buf);
    if (!s_zb) {
        s_surfaces = 0;
        uart_puts_raw("[TinyGL] ERROR: ZB_open failed (OOM?)\n");
        return;
    }

    s_stamp_surface_alpha();

    /* Hand ZBuffer to TinyGL context */
    glInit(s_zb);

    uart_puts_raw("[GL] TinyGL ZBuffer init\n");
}

/* ── Per-surface context isolation (matching VirGL / POSIX architecture) ── */

typedef struct tinygl_context_s {
    GLContext  gl;
    ZBuffer   *zb;
    int        w;
    int        h;
    void      *pixel_buf;
} tinygl_context_t;

void tinygl_backend_resize(int w, int h, void *pixel_buf) {
    if (!s_zb) return;
    const int fresh = (pixel_buf != s_pixel_buf) || (w != s_width) || (h != s_height);
    if (!fresh) return;
    s_width     = w;
    s_height    = h;
    s_pixel_buf = pixel_buf;
    if (gl_current_context) {
        tinygl_context_t *ctx = (tinygl_context_t *)gl_current_context;
        ctx->w = w;
        ctx->h = h;
        ctx->pixel_buf = pixel_buf;
    }
    ZB_resize(s_zb, pixel_buf, w, h);
    s_stamp_surface_alpha();

    glViewport(0, 0, w, h);
}

int tinygl_backend_shutdown(void) {
    if (!s_zb) return 0;

    if (s_surfaces > 1) {
        s_surfaces--;
        s_zb->pbuf  = NULL;
        s_pixel_buf = NULL;
        s_width     = 0;
        s_height    = 0;
        uart_puts_raw("[GL] TinyGL: one window surface closed with others still live -- context "
                      "kept, raster detached until the next bind\n");
        return 1;
    }

    s_surfaces  = 0;
    s_ctx_live  = 0;
    uart_puts_raw("[GL] TinyGL: last window surface closed -- context and textures freed\n");
    glClose();
    ZB_close(s_zb);
    s_zb        = NULL;
    s_pixel_buf = NULL;
    s_width     = 0;
    s_height    = 0;
    return 0;
}

void tinygl_backend_make_current_ctx(void **p_ctx, int w, int h, void *pixel_buf) {
    if (!p_ctx) {
        tinygl_backend_resize(w, h, pixel_buf);
        return;
    }

    tinygl_context_t *ctx = (tinygl_context_t *)(*p_ctx);
    if (ctx && gl_current_context == &ctx->gl && s_zb == ctx->zb
        && s_pixel_buf == pixel_buf && s_width == w && s_height == h
        && ctx->zb && ctx->zb->pbuf == pixel_buf) {
        return;
    }
    if (!ctx) {
        ctx = (tinygl_context_t *)calloc(1, sizeof(tinygl_context_t));
        if (!ctx) {
            tinygl_backend_resize(w, h, pixel_buf);
            return;
        }
        ctx->w = w;
        ctx->h = h;
        ctx->pixel_buf = pixel_buf;
#if defined(BTRON_PS2_TARGET)

        if (s_zb)
            ctx->zb = s_zb;
        else
            ctx->zb = ZB_open(w, h, ZB_MODE_RGBA, pixel_buf);
#else
        ctx->zb = ZB_open(w, h, ZB_MODE_RGBA, pixel_buf);
#endif
        if (!ctx->zb) {
            free(ctx);
            tinygl_backend_resize(w, h, pixel_buf);
            return;
        }
        if (pixel_buf) {
            COLOR *px = (COLOR *)pixel_buf;
            int n = w * h;
            for (int i = 0; i < n; i++) px[i] |= 0xFF000000u;
        }
        gl_init_context(&ctx->gl, ctx->zb);

        if (gl_ctx.shared_state.lists) {
            if (ctx->gl.shared_state.lists && ctx->gl.shared_state.lists != gl_ctx.shared_state.lists) {
                gl_free(ctx->gl.shared_state.lists);
            }
            if (ctx->gl.shared_state.texture_hash_table && ctx->gl.shared_state.texture_hash_table != gl_ctx.shared_state.texture_hash_table) {
                gl_free(ctx->gl.shared_state.texture_hash_table);
            }
            if (ctx->gl.shared_state.buffers && ctx->gl.shared_state.buffers != gl_ctx.shared_state.buffers) {
                gl_free(ctx->gl.shared_state.buffers);
            }
            ctx->gl.shared_state = gl_ctx.shared_state;
            ctx->gl.current_texture = gl_ctx.current_texture;
        }

        *p_ctx = ctx;
        s_ctx_live++;
    }

#if defined(BTRON_PS2_TARGET)

    if (gl_active_backend() == GL_BACKEND_EEGS && ctx->zb) {
        gl_current_context = &ctx->gl;
        if (s_zb)
            ctx->zb = s_zb;
        ctx->gl.zb = ctx->zb;
        *p_ctx = ctx;
        return;
    }
#endif

    /* Switch active context and raster buffer */
    gl_current_context = &ctx->gl;
    s_zb = ctx->zb;
    s_pixel_buf = pixel_buf;
    s_width = w;
    s_height = h;

    {
        const int size_changed = (ctx->w != w || ctx->h != h);
        const int zb_mismatch = ctx->zb && (ctx->zb->xsize != w || ctx->zb->ysize != h);
        if (size_changed || zb_mismatch) {

            ctx->w = w;
            ctx->h = h;
            ctx->pixel_buf = pixel_buf;
            ZB_resize(ctx->zb, pixel_buf, w, h);
            if (size_changed && pixel_buf) {
                COLOR *px = (COLOR *)pixel_buf;
                int n = w * h;
                for (int i = 0; i < n; i++) px[i] |= 0xFF000000u;
            }
            glViewport(0, 0, w, h);
        } else if (ctx->pixel_buf != pixel_buf || (ctx->zb && ctx->zb->pbuf != pixel_buf)) {
            ctx->pixel_buf = pixel_buf;
            if (ctx->zb) ctx->zb->pbuf = pixel_buf;
        }
    }
    if (ctx->zb) ctx->zb->pbuf = pixel_buf;
    ctx->gl.zb = ctx->zb;
}

void tinygl_backend_destroy_ctx(void *ctx_ptr) {
    if (!ctx_ptr) return;
    tinygl_context_t *ctx = (tinygl_context_t *)ctx_ptr;
    if (gl_current_context == &ctx->gl) {
        gl_current_context = &gl_ctx;
        s_zb = gl_ctx.zb;
    }
    /* If sharing shared_state with gl_ctx, do not free the shared tables */
    if (ctx->gl.shared_state.lists == gl_ctx.shared_state.lists) {
        ctx->gl.shared_state.lists = NULL;
        ctx->gl.shared_state.texture_hash_table = NULL;
        ctx->gl.shared_state.buffers = NULL;
    }
    gl_close_context(&ctx->gl);
    if (ctx->zb) {
#if defined(BTRON_PS2_TARGET)
        /* Shared with the process zbuf — closed by tinygl_backend_shutdown. */
        if (ctx->zb != s_zb && ctx->zb != gl_ctx.zb)
            ZB_close(ctx->zb);
#else
        ZB_close(ctx->zb);
#endif
        ctx->zb = NULL;
    }
    free(ctx);
    if (s_ctx_live > 0) s_ctx_live--;
    if (s_surfaces > 0) s_surfaces--;

    if (s_ctx_live > 0 || s_surfaces > 0) {
        if (s_zb) s_zb->pbuf = NULL;
        s_pixel_buf = NULL;
        s_width = 0;
        s_height = 0;
        uart_puts_raw("[GL] TinyGL: one window surface closed with others still live -- context "
                      "kept, raster detached until the next bind\n");
        return;
    }
    (void)tinygl_backend_shutdown();
}

/* ── TinyGL GL wrappers ───────────────────────────────────────────── */

static void tgl_begin(GLenum mode)                        { glBegin((GLint)mode); }
static void tgl_end(void)                                 { glEnd(); }
static void tgl_vertex3f(GLfloat x, GLfloat y, GLfloat z) { glVertex3f(x, y, z); }
static void tgl_normal3f(GLfloat x, GLfloat y, GLfloat z) { glNormal3f(x, y, z); }
static void tgl_color3f(GLfloat r, GLfloat g, GLfloat b)  { glColor3f(r, g, b); }
static void tgl_color3fv(const GLfloat *v)                { glColor3fv((GLfloat *)v); }
static void tgl_matrix_mode(GLenum mode)                  { glMatrixMode((GLint)mode); }
static void tgl_load_identity(void)                       { glLoadIdentity(); }
static void tgl_push_matrix(void)                         { glPushMatrix(); }
static void tgl_pop_matrix(void)                          { glPopMatrix(); }
static void tgl_rotate_f(GLfloat a, GLfloat x,
                          GLfloat y, GLfloat z)           { glRotatef(a, x, y, z); }
static void tgl_translate_f(GLfloat x, GLfloat y, GLfloat z){ glTranslatef(x, y, z); }
static void tgl_frustum(double l, double r, double b,
                         double t, double n, double f)    { glFrustum(l, r, b, t, n, f); }
static void tgl_viewport(GLint x, GLint y, GLsizei w, GLsizei h) { glViewport(x, y, w, h); }
static void tgl_clear(GLbitfield mask)                    { glClear((GLint)mask); }
static void tgl_clear_color(GLfloat r, GLfloat g,
                             GLfloat b, GLfloat a)        { glClearColor(r, g, b, a); }
static void tgl_enable(GLenum cap)                        { glEnable((GLint)cap); }
static void tgl_disable(GLenum cap)                       { glDisable((GLint)cap); }
static void tgl_shade_model(GLenum mode)                  { glShadeModel((GLint)mode); }
static void tgl_light_fv(GLenum light, GLenum pname,
                          const GLfloat *p)               { glLightfv((GLint)light, (GLint)pname, (GLfloat *)p); }
static void tgl_material_fv(GLenum face, GLenum pname,
                             const GLfloat *p)            { glMaterialfv((GLint)face, (GLint)pname, (GLfloat *)p); }
static GLuint tgl_gen_lists(GLsizei range)                { return (GLuint)glGenLists((GLint)range); }
static void tgl_new_list(GLuint list, GLenum mode)        { glNewList((GLint)list, (GLint)mode); }
static void tgl_end_list(void)                            { glEndList(); }
static void tgl_call_list(GLuint list)                    { glCallList((GLint)list); }
static void tgl_tex_coord2f(GLfloat s, GLfloat t)         { glTexCoord2f(s, t); }
static void tgl_tex_coord2fv(const GLfloat *v)            { glTexCoord2fv((GLfloat *)v); }
static void tgl_gen_textures(GLsizei n, GLuint *textures) { glGenTextures(n, (GLuint *)textures); }
static void tgl_bind_texture(GLenum target, GLuint texture) { glBindTexture((GLint)target, (GLint)texture); }
static void tgl_tex_image_2d(GLenum target, GLint level, GLint components,
                             GLsizei width, GLsizei height, GLint border,
                             GLenum format, GLenum type, const void *pixels) {
    glTexImage2D((GLint)target, level, components, width, height, border, (GLint)format, (GLint)type, (void *)pixels);
}
static void tgl_tex_parameteri(GLenum target, GLenum pname, GLint param) {
    glTexParameteri((GLint)target, (GLint)pname, param);
}

static void tgl_blend_func(GLenum src, GLenum dst)              { glBlendFunc((GLint)src, (GLint)dst); }
static void tgl_color4f(GLfloat r, GLfloat g,
                        GLfloat b, GLfloat a)                   { glColor4f(r, g, b, a); }
static void tgl_vertex2f(GLfloat x, GLfloat y)                  { glVertex2f(x, y); }

static void tgl_ortho(double l, double r, double b,
                      double t, double n, double f) {
    GLfloat m[16];
    double rl = r - l, tb = t - b, fn = f - n;
    if (rl == 0.0 || tb == 0.0 || fn == 0.0) return;
    memset(m, 0, sizeof(m));
    m[0]  = (GLfloat)(2.0 / rl);
    m[5]  = (GLfloat)(2.0 / tb);
    m[10] = (GLfloat)(-2.0 / fn);
    m[12] = (GLfloat)(-(r + l) / rl);
    m[13] = (GLfloat)(-(t + b) / tb);
    m[14] = (GLfloat)(-(f + n) / fn);
    m[15] = 1.0f;
    glMultMatrixf(m);
}
