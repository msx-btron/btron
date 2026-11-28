#include "zgl.h"
#include "../gles/grid_map.h"
#include "../../../drivers/playstation2/ps2_gs_pack.h" /* gs_float_scale_pow2(), the ST field's unit */

#if defined(BTRON_PS2_TARGET) && defined(BTRON_PS2_FP_HW)
#include "../../../drivers/playstation2/ps2_fp.h" /* ps2_sf_fixsfsi(): the truncate, with its band table */

static inline GLint TGL_TRUNC(GLfloat f)
{
    uint32_t bits;
    __builtin_memcpy(&bits, &f, sizeof bits);
    return (GLint)ps2_sf_fixsfsi(bits);
}
#else
#define TGL_TRUNC(f) ((GLint)(f))
#endif

void tgl_vertex_to_viewport(GLVertex* v) {
	GLContext* c = gl_get_context();
	{
		GLfloat winv = 1.0 / v->pc.W;
		v->zp.x = TGL_TRUNC(v->pc.X * winv * c->viewport.scale.X + c->viewport.trans.X);
		v->zp.y = TGL_TRUNC(v->pc.Y * winv * c->viewport.scale.Y + c->viewport.trans.Y);
		v->zp.z = TGL_TRUNC(v->pc.Z * winv * c->viewport.scale.Z + c->viewport.trans.Z);
	}

	v->zp.r = TGL_TRUNC(v->color.v[0] * COLOR_CORRECTED_MULT_MASK + COLOR_MIN_MULT) & COLOR_MASK;
	v->zp.g = TGL_TRUNC(v->color.v[1] * COLOR_CORRECTED_MULT_MASK + COLOR_MIN_MULT) & COLOR_MASK;
	v->zp.b = TGL_TRUNC(v->color.v[2] * COLOR_CORRECTED_MULT_MASK + COLOR_MIN_MULT) & COLOR_MASK;
	v->zp.a = TGL_TRUNC(v->color.v[3] * COLOR_CORRECTED_MULT_MASK + COLOR_MIN_MULT) & COLOR_MASK;

	if (c->texture_2d_enabled && c->current_texture != NULL) {
		/* The texture's own extent, not the implementation's default: see GLImage. */
		const GLImage* im = &c->current_texture->images[0];
		v->zp.s = TGL_TRUNC(v->tex_coord.X * im->sscale + im->soff);
		v->zp.t = TGL_TRUNC(v->tex_coord.Y * im->tscale + im->toff);
	}
}

void tgl_vertex_transform(GLVertex* v) {
	GLfloat* m;
	GLContext* c = gl_get_context();

	if (c->lighting_enabled)

	{
		/* eye coordinates needed for lighting */
		V4* n;
		m = &c->matrix_stack_ptr[0]->m[0][0];
		v->ec.X = (v->coord.X * m[0] + v->coord.Y * m[1] + v->coord.Z * m[2] + m[3]);
		v->ec.Y = (v->coord.X * m[4] + v->coord.Y * m[5] + v->coord.Z * m[6] + m[7]);
		v->ec.Z = (v->coord.X * m[8] + v->coord.Y * m[9] + v->coord.Z * m[10] + m[11]);
		v->ec.W = (v->coord.X * m[12] + v->coord.Y * m[13] + v->coord.Z * m[14] + m[15]);

		/* projection coordinates */
		m = &c->matrix_stack_ptr[1]->m[0][0];
		v->pc.X = (v->ec.X * m[0] + v->ec.Y * m[1] + v->ec.Z * m[2] + v->ec.W * m[3]);
		v->pc.Y = (v->ec.X * m[4] + v->ec.Y * m[5] + v->ec.Z * m[6] + v->ec.W * m[7]);
		v->pc.Z = (v->ec.X * m[8] + v->ec.Y * m[9] + v->ec.Z * m[10] + v->ec.W * m[11]);
		v->pc.W = (v->ec.X * m[12] + v->ec.Y * m[13] + v->ec.Z * m[14] + v->ec.W * m[15]);

		m = &c->matrix_model_view_inv.m[0][0];
		n = &c->current_normal;

		v->normal.X = (n->X * m[0] + n->Y * m[1] + n->Z * m[2]);
		v->normal.Y = (n->X * m[4] + n->Y * m[5] + n->Z * m[6]);
		v->normal.Z = (n->X * m[8] + n->Y * m[9] + n->Z * m[10]);

		if (c->normalize_enabled) {
			tgl_vertex_normalize(&v->normal);
		}
	}

	else {
		/* no eye coordinates needed, no normal */
		/* NOTE: W = 1 is assumed */
		m = &c->matrix_model_projection.m[0][0];

		v->pc.X = (v->coord.X * m[0] + v->coord.Y * m[1] + v->coord.Z * m[2] + m[3]);
		v->pc.Y = (v->coord.X * m[4] + v->coord.Y * m[5] + v->coord.Z * m[6] + m[7]);
		v->pc.Z = (v->coord.X * m[8] + v->coord.Y * m[9] + v->coord.Z * m[10] + m[11]);
		if (c->matrix_model_projection_no_w_transform) {
			v->pc.W = m[15];
		} else {
			v->pc.W = (v->coord.X * m[12] + v->coord.Y * m[13] + v->coord.Z * m[14] + m[15]);
		}
	}

	v->clip_code = gl_clipcode(v->pc.X, v->pc.Y, v->pc.Z, v->pc.W);
}

static inline GLuint grid_channel_byte(GLfloat v)
{
	return (GLuint)((TGL_TRUNC(v * COLOR_CORRECTED_MULT_MASK + COLOR_MIN_MULT) & COLOR_MASK) >> 16);
}

int tgl_grid_map(tgl_grid_map_t* out) {
	GLContext* c = gl_get_context();
	const GLfloat* m;

	if (out == NULL) return -1;
	if (c == NULL) { out->refuse = TGL_GRID_REFUSE_ARG; return -1; }

	if (c->matrix_model_projection_updated) {
		out->refuse = TGL_GRID_REFUSE_STALE;
		return -1;
	}

	if (c->lighting_enabled) {
		out->refuse = TGL_GRID_REFUSE_LIGHT;
		return -1;
	}
	if (c->texture_2d_enabled) {
		out->refuse = TGL_GRID_REFUSE_TEX;
		return -1;
	}

	m = &c->matrix_model_projection.m[0][0];
	if (!c->matrix_model_projection_no_w_transform) {
		out->refuse = TGL_GRID_REFUSE_W;
		return -1;
	}

	if (m[1] != 0.0f || m[4] != 0.0f) {
		out->refuse = TGL_GRID_REFUSE_SKEW;
		return -1;
	}

	out->mx = m[0];
	out->xc = m[3];
	out->my = m[5];
	out->yc = m[7];
	out->winv = 1.0 / m[15];
	out->scale_x = c->viewport.scale.X;
	out->trans_x = c->viewport.trans.X;
	out->scale_y = c->viewport.scale.Y;
	out->trans_y = c->viewport.trans.Y;

	out->vp_x0 = (GLint)c->viewport.xmin;
	out->vp_x1 = (GLint)(c->viewport.xmin + c->viewport.xsize - 1);
	out->vp_y0 = (GLint)c->viewport.ymin;
	out->vp_y1 = (GLint)(c->viewport.ymin + c->viewport.ysize - 1);

	out->a_byte = (GLuint)grid_channel_byte(c->current_color.W);

	out->smooth = (c->current_shade_model == GL_SMOOTH) ? 1u : 0u;
	out->blended = 0u;
	out->brighten = 0u;
#if TGL_FEATURE_BLEND == 1
	if (c->zb != NULL && c->zb->enable_blend != 0) {
		out->blended = 1u;
		if (TGL_BLEND_IS_BRIGHTEN(c->zb)) out->brighten = 1u;
	}
#endif

	out->refuse = TGL_GRID_REFUSE_NONE;
	out->ok = 1u;
	return 0;
}

void tgl_grid_map_points(const tgl_grid_map_t* m, const float* xs, const float* ys,
                         const float* bri, int n, tgl_grid_pt_t* out) {
	int i;

	if (m == NULL || !m->ok) return;
	if (xs == NULL || ys == NULL || bri == NULL || out == NULL) return;

	for (i = 0; i < n; i++) {

		GLfloat pcx = (GLfloat)(GLfloat)((GLfloat)xs[i] * m->mx);

		pcx = (GLfloat)(pcx + m->xc);
		out[i].x_px = TGL_TRUNC(pcx * m->winv * m->scale_x + m->trans_x);
	}

	for (i = 0; i < n; i++) {
		GLfloat pcy = (GLfloat)(GLfloat)((GLfloat)ys[i] * m->my);

		pcy = (GLfloat)(pcy + m->yc);
		out[i].y_px = TGL_TRUNC(pcy * m->winv * m->scale_y + m->trans_y);
	}

	for (i = 0; i < n; i++) {

		const GLuint grey = grid_channel_byte((GLfloat)bri[i]);

		out[i].rgba = (grey & 0xFFu) | ((grey & 0xFFu) << 8) | ((grey & 0xFFu) << 16) |
		              (m->a_byte << 24);
	}
}

#define TGL_TEX_S_SHIFT (ZB_POINT_S_FRAC_BITS + 1)
#define TGL_TEX_T_SHIFT (ZB_POINT_T_FRAC_BITS + 1)

int tgl_grid_map_tex(tgl_tex_map_t* out) {
	GLContext* c = gl_get_context();
	const GLfloat* m;
	const GLImage* im;

	if (out == NULL) return -1;
	if (c == NULL) { out->g.refuse = TGL_GRID_REFUSE_ARG; return -1; }

	if (!c->texture_2d_enabled || c->current_texture == NULL) {
		out->g.refuse = TGL_GRID_REFUSE_NOTEX;
		return -1;
	}
	im = &c->current_texture->images[0];
	if (im->pixmap == NULL) {
		out->g.refuse = TGL_GRID_REFUSE_NOTEX;
		return -1;
	}

	if (c->matrix_model_projection_updated) {
		out->g.refuse = TGL_GRID_REFUSE_STALE;
		return -1;
	}
	if (c->lighting_enabled) {
		out->g.refuse = TGL_GRID_REFUSE_LIGHT;
		return -1;
	}

	m = &c->matrix_model_projection.m[0][0];
	if (!c->matrix_model_projection_no_w_transform) {
		out->g.refuse = TGL_GRID_REFUSE_W;
		return -1;
	}
	if (m[1] != 0.0f || m[4] != 0.0f) {
		out->g.refuse = TGL_GRID_REFUSE_SKEW;
		return -1;
	}

	out->g.mx = m[0];
	out->g.xc = m[3];
	out->g.my = m[5];
	out->g.yc = m[7];
	out->g.winv = 1.0 / m[15];
	out->g.scale_x = c->viewport.scale.X;
	out->g.trans_x = c->viewport.trans.X;
	out->g.scale_y = c->viewport.scale.Y;
	out->g.trans_y = c->viewport.trans.Y;

	out->g.vp_x0 = (GLint)c->viewport.xmin;
	out->g.vp_x1 = (GLint)(c->viewport.xmin + c->viewport.xsize - 1);
	out->g.vp_y0 = (GLint)c->viewport.ymin;
	out->g.vp_y1 = (GLint)(c->viewport.ymin + c->viewport.ysize - 1);

	out->g.smooth = (c->current_shade_model == GL_SMOOTH) ? 1u : 0u;
	out->g.blended = 0u;
	out->g.brighten = 0u;
#if TGL_FEATURE_BLEND == 1
	if (c->zb != NULL && c->zb->enable_blend != 0) {
		out->g.blended = 1u;
		if (TGL_BLEND_IS_BRIGHTEN(c->zb)) out->g.brighten = 1u;
	}
#endif

	out->sscale = im->sscale;
	out->soff = im->soff;
	out->tscale = im->tscale;
	out->toff = im->toff;
	out->pixmap = im->pixmap;

	out->g.refuse = TGL_GRID_REFUSE_NONE;
	out->g.ok = 1u;
	return 0;
}

void tgl_grid_map_tex_points(const tgl_tex_map_t* m, const float* xs, const float* ys,
                             const float* us, const float* vs, const float* cols, int n,
                             tgl_tex_pt_t* out) {
	int i;

	if (m == NULL || !m->g.ok) return;
	if (xs == NULL || ys == NULL || us == NULL || vs == NULL || cols == NULL || out == NULL)
		return;

	for (i = 0; i < n; i++) {
		GLfloat pcx = (GLfloat)(GLfloat)((GLfloat)xs[i] * m->g.mx);

		pcx = (GLfloat)(pcx + m->g.xc);
		out[i].x_px = TGL_TRUNC(pcx * m->g.winv * m->g.scale_x + m->g.trans_x);
	}

	for (i = 0; i < n; i++) {
		GLfloat pcy = (GLfloat)(GLfloat)((GLfloat)ys[i] * m->g.my);

		pcy = (GLfloat)(pcy + m->g.yc);
		out[i].y_px = TGL_TRUNC(pcy * m->g.winv * m->g.scale_y + m->g.trans_y);
	}

	for (i = 0; i < n; i++) {

		const GLint s_fp = TGL_TRUNC(us[i] * m->sscale + m->soff);
		const GLint t_fp = TGL_TRUNC(vs[i] * m->tscale + m->toff);

		out[i].s = gs_float_scale_pow2((float)s_fp, TGL_TEX_S_SHIFT);
		out[i].t = gs_float_scale_pow2((float)t_fp, TGL_TEX_T_SHIFT);
	}

	for (i = 0; i < n; i++) {

		const GLuint r = grid_channel_byte((GLfloat)cols[i * 4 + 0]);
		const GLuint g = grid_channel_byte((GLfloat)cols[i * 4 + 1]);
		const GLuint b = grid_channel_byte((GLfloat)cols[i * 4 + 2]);
		const GLuint a = grid_channel_byte((GLfloat)cols[i * 4 + 3]);

		out[i].rgba = (r & 0xFFu) | ((g & 0xFFu) << 8) | ((b & 0xFFu) << 16) | ((a & 0xFFu) << 24);
	}
}
