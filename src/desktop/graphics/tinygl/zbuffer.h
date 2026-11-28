#ifndef _tgl_zbuffer_h_
#define _tgl_zbuffer_h_

#include "zfeatures.h"
#include <graphics/gl.h>

#define ZB_Z_BITS 16

#define ZB_POINT_Z_FRAC_BITS 14

#define ZB_TEX_S_SHIFT (ZB_POINT_S_FRAC_BITS + 1 - LOG2_PSZB)
#define ZB_TEX_T_SHIFT_BASE (ZB_POINT_T_FRAC_BITS + 1 - LOG2_PSZB)

#define COLOR_MULT_MASK (0xff0000)
#define COLOR_CORRECTED_MULT_MASK (0xfe0000)
#define COLOR_MASK 		(0xffffff)
#define COLOR_MIN_MULT (0x00ffff)
#define COLOR_SHIFT		16

#if defined(BTRON_PS2_TARGET)
/* red lands in the low byte, blue at bits 16-23 */
#define TGL_RED_FIELD_SHIFT 0
#define TGL_BLUE_FIELD_SHIFT 16
#define COLOR_R_GET32(r) (((r) >> 16) & 0xff)
#define COLOR_B_GET32(b) ((b) & 0xff0000)
#else
#define TGL_RED_FIELD_SHIFT 16
#define TGL_BLUE_FIELD_SHIFT 0
#define COLOR_R_GET32(r) ((r) & 0xff0000)
#define COLOR_B_GET32(b) ((b >> 16) & 0xff)
#endif
#define COLOR_G_GET32(g) ((g>>8) & 0xff00)

#if TGL_FEATURE_RENDER_BITS == 32
#define ZB_FB_ALPHA 0xFF000000u
#else
#define ZB_FB_ALPHA 0u /* a 16-bit PIXEL has no alpha channel to carry */
#endif
#define FB_PIXEL(v) ((PIXEL)((v) | ZB_FB_ALPHA))

#define COLOR_R_GET16(r) ((r>>8) & 0xF800)
#define COLOR_G_GET16(g) ((((g)) >> 13) & 0x07E0)
#define COLOR_B_GET16(b) (((b) >> 19) & 31)

#if TGL_FEATURE_RENDER_BITS == 32
#define RGB_TO_PIXEL(r,g,b) \
  ( COLOR_R_GET32(r) | COLOR_G_GET32(g) | COLOR_B_GET32(b) )
#elif TGL_FEATURE_RENDER_BITS == 16
#define RGB_TO_PIXEL(r,g,b) \
	( COLOR_R_GET16(r) | COLOR_G_GET16(g) | COLOR_B_GET16(b)  )
#endif

/*by DRAW_INIT() from the GLImage that ZB_setTexture() was given.*/
#define TEXTURE_SAMPLE(texture, s, t)														\
 (*(PIXEL*)( (GLbyte*)texture + 															\
   ( (((s) & tsmask) >> ZB_TEX_S_SHIFT) | (((t) & ttmask) >> ttshift) )					\
 ))

#define ZB_DEPTH_WRITE(zb) ((zb)->depth_test ? (zb)->depth_write : 0)

/* display modes */
#define ZB_MODE_5R6G5B  1  /* true color 16 bits */
#define ZB_MODE_INDEX   2  /* color index 8 bits */
#define ZB_MODE_RGBA    3  /* 32 bit ABGR mode */
#define ZB_MODE_RGB24   4  /* 24 bit rgb mode */
#define ZB_NB_COLORS    225 /* number of colors for 8 bit display */

#define TGL_CLAMPI(imp) ( (imp>0)?((imp>COLOR_MASK)?COLOR_MASK:imp):0   )

#if TGL_FEATURE_RENDER_BITS == 32

/* 32 bit mode */

#if defined(BTRON_PS2_TARGET)
#define GET_REDDER(p) ((p & 0xff) << 16)
#define GET_BLUEER(p) ((p & 0xff0000))
#define GET_RED(p) (p & 0xff)
#define GET_BLUE(p) ((p >> 16) & 0xff)
#else
#define GET_REDDER(p) ((p & 0xff0000))
#define GET_BLUEER(p) ((p & 0xff) << 16)
#define GET_RED(p) ((p >> 16) & 0xff)
#define GET_BLUE(p) (p & 0xff)
#endif
#define GET_GREENER(p) ((p & 0xff00) << 8)
/*These never change, DO NOT CHANGE THESE BASED ON COLOR INTERP BIT DEPTH*/
#define GET_GREEN(p) ((p>>8)&0xff)
typedef GLuint PIXEL;
#define PSZB 4
#define LOG2_PSZB 2
/* A 32-bit PIXEL carries the texel's alpha in its top byte. */
#define TGL_TEX_ALPHA(t) (((t) >> 24) & 0xff)

#elif TGL_FEATURE_RENDER_BITS == 16

/* 16 bit mode */
#define GET_REDDER(p) ((p & 0xF800)<<8)
#define GET_GREENER(p) ((p & 0x07E0)<<13)
#define GET_BLUEER(p) ((p & 31)<<19)
/*DO NOT CHANGE THESE BASED ON COLOR INTERP BITDEPTH*/
#define GET_RED(p) ((p & 0xF800)>>8)
#define GET_GREEN(p) ((p & 0x07E0)>>3)
#define GET_BLUE(p) ((p & 31)<<3)

typedef GLushort PIXEL;
#define PSZB 2
#define LOG2_PSZB 1
/* A 16-bit PIXEL has no alpha channel: 5R6G5B textures are opaque. */
#define TGL_TEX_ALPHA(t) 255

#else
#error "wrong TGL_FEATURE_RENDER_BITS"
#endif

#if TGL_FEATURE_LIT_TEXTURES == 1
#define RGB_MIX_FUNC(rr, gg, bb, tpix) \
	RGB_TO_PIXEL( \
		((rr * GET_RED(tpix))>>8),\
		((gg * GET_GREEN(tpix))>>8),\
		((bb * GET_BLUE(tpix))>>8)\
	)
#else
#define RGB_MIX_FUNC(rr, gg, bb, tpix)(tpix)
#endif

#define TGL_NO_BLEND_FUNC(source, srcalpha, dest){dest = FB_PIXEL(source);}
#define TGL_NO_BLEND_FUNC_RGB(rr, gg, bb, srcalpha, dest){dest = FB_PIXEL(RGB_TO_PIXEL(rr,gg,bb));}

#if TGL_FEATURE_BLEND == 1

#define TGL_BLEND_VARS                                                                                                                                           \
	GLuint zbblendeq = zb->blendeq;                                                                                                                              \
	GLuint sfactor = zb->sfactor;                                                                                                                                \
	GLuint dfactor = zb->dfactor;                                                                                                                                \
	const GLuint tglblend_alpha = (zbblendeq == GL_FUNC_ADD && sfactor == GL_SRC_ALPHA && dfactor == GL_ONE_MINUS_SRC_ALPHA);                                     \
	const GLuint tglblend_brighten = (zbblendeq == GL_FUNC_ADD && sfactor == GL_DST_COLOR && dfactor == GL_ONE);

#define TGL_BLEND_IS_ALPHA(zb)     ((zb)->blendeq == GL_FUNC_ADD && (zb)->sfactor == GL_SRC_ALPHA && (zb)->dfactor == GL_ONE_MINUS_SRC_ALPHA)
#define TGL_BLEND_IS_BRIGHTEN(zb)  ((zb)->blendeq == GL_FUNC_ADD && (zb)->sfactor == GL_DST_COLOR  && (zb)->dfactor == GL_ONE)

/*SORCERY to achieve 32 bit signed integer clamping*/

#define TGL_BLEND_SWITCH_CASE(sr,sg,sb,dr,dg,db,dest) 									\
		switch(zbblendeq){															\
			case GL_FUNC_ADD:															\
			default:																	\
				sr+=dr;sg+=dg;sb+=db;													\
				sr = TGL_CLAMPI(sr);													\
				sg = TGL_CLAMPI(sg);													\
				sb = TGL_CLAMPI(sb);													\
				dest = FB_PIXEL(RGB_TO_PIXEL(sr,sg,sb));											\
			break;																		\
			case GL_FUNC_SUBTRACT:														\
				sr-=dr;sg-=dg;sb-=db;													\
				sr = TGL_CLAMPI(sr);													\
				sg = TGL_CLAMPI(sg);													\
				sb = TGL_CLAMPI(sb);													\
				dest = FB_PIXEL(RGB_TO_PIXEL(sr,sg,sb));											\
			break;																		\
			case GL_FUNC_REVERSE_SUBTRACT:												\
				sr=dr-sr;sg=dg-sg;sb=db-sb;												\
				sr = TGL_CLAMPI(sr);													\
				sg = TGL_CLAMPI(sg);													\
				sb = TGL_CLAMPI(sb);													\
				dest = FB_PIXEL(RGB_TO_PIXEL(sr,sg,sb));											\
			break;																		\
			  																			\
		}

#define TGL_BLEND_FACTOR(which, cr, cg, cb, scr, scg, scb, dcr, dcg, dcb, sa)			\
		switch(which){																	\
			case GL_ONE:																\
			default:																	\
			break;																		\
			case GL_SRC_ALPHA:															\
			cr=(cr*sa)>>8; cg=(cg*sa)>>8; cb=(cb*sa)>>8; break;							\
			case GL_ONE_MINUS_SRC_ALPHA:												\
			cr=(cr*(255-sa))>>8; cg=(cg*(255-sa))>>8; cb=(cb*(255-sa))>>8; break;		\
			case GL_SRC_COLOR:															\
			cr=(cr*((scr>>16)&0xff))>>8; cg=(cg*((scg>>16)&0xff))>>8;					\
			cb=(cb*((scb>>16)&0xff))>>8; break;											\
			case GL_ONE_MINUS_SRC_COLOR:												\
			cr=(cr*(255-((scr>>16)&0xff)))>>8; cg=(cg*(255-((scg>>16)&0xff)))>>8;		\
			cb=(cb*(255-((scb>>16)&0xff)))>>8; break;									\
			case GL_DST_COLOR:															\
			cr=(cr*((dcr>>16)&0xff))>>8; cg=(cg*((dcg>>16)&0xff))>>8;					\
			cb=(cb*((dcb>>16)&0xff))>>8; break;											\
			case GL_ONE_MINUS_DST_COLOR:												\
			cr=(cr*(255-((dcr>>16)&0xff)))>>8; cg=(cg*(255-((dcg>>16)&0xff)))>>8;		\
			cb=(cb*(255-((dcb>>16)&0xff)))>>8; break;									\
			case GL_ZERO:																\
			cr=0;cg=0;cb=0; break;														\
		}

#define TGL_ALPHA_BYTE(a) (((a) >> 16) & 0xff)

#define TGL_BLEND_ALPHA_ADD(sr, sg, sb, dr, dg, db, sa, dest)                                                                                    \
	GLuint tb_ia_ = 255 - (sa);                                                                                                                     \
	GLint tb_d_;                                                                                                                                    \
	GLuint tb_v_;                                                                                                                                   \
	sr = (sr * (sa)) >> 8;                                                                                                                       \
	sg = (sg * (sa)) >> 8;                                                                                                                       \
	sb = (sb * (sa)) >> 8;                                                                                                                       \
	tb_d_ = (GLint)((sr + ((dr * tb_ia_) >> 8)) >> 16) - 255;                                                                                          \
	tb_v_ = (GLuint)(255 + (tb_d_ & (tb_d_ >> 31))) << TGL_RED_FIELD_SHIFT;                                                                                \
	tb_d_ = (GLint)((sg + ((dg * tb_ia_) >> 8)) >> 16) - 255;                                                                                          \
	tb_v_ |= (GLuint)(255 + (tb_d_ & (tb_d_ >> 31))) << 8;                                                                                                \
	tb_d_ = (GLint)((sb + ((db * tb_ia_) >> 8)) >> 16) - 255;                                                                                          \
	tb_v_ |= (GLuint)(255 + (tb_d_ & (tb_d_ >> 31))) << TGL_BLUE_FIELD_SHIFT;                                                                              \
	dest = FB_PIXEL(tb_v_);

#define TGL_BLEND_BRIGHTEN(sr, sg, sb, dr, dg, db, dest)                                                                                     \
	GLint tbb_d_;                                                                                                                             \
	sr = ((sr * (dr >> 16)) >> 8) + dr;                                                                                                       \
	sg = ((sg * (dg >> 16)) >> 8) + dg;                                                                                                       \
	sb = ((sb * (db >> 16)) >> 8) + db;                                                                                                       \
	tbb_d_ = (GLint)sr - COLOR_MASK;                                                                                                          \
	sr = (GLuint)(COLOR_MASK + (tbb_d_ & (tbb_d_ >> 31)));                                                                                     \
	tbb_d_ = (GLint)sg - COLOR_MASK;                                                                                                          \
	sg = (GLuint)(COLOR_MASK + (tbb_d_ & (tbb_d_ >> 31)));                                                                                     \
	tbb_d_ = (GLint)sb - COLOR_MASK;                                                                                                          \
	sb = (GLuint)(COLOR_MASK + (tbb_d_ & (tbb_d_ >> 31)));                                                                                     \
	dest = FB_PIXEL(RGB_TO_PIXEL(sr, sg, sb));

#define TGL_BLEND_FUNC(source, srcalpha, dest){											\
	if (tglblend_alpha){															\
		GLuint sa_ = (srcalpha);															\
		GLuint s_ = (source);																\
		GLuint d_ = (dest);																\
		GLuint sr_ = GET_REDDER(s_), sg_ = GET_GREENER(s_), sb_ = GET_BLUEER(s_);			\
		GLuint dr_ = GET_REDDER(d_), dg_ = GET_GREENER(d_), db_ = GET_BLUEER(d_);			\
		TGL_BLEND_ALPHA_ADD(sr_, sg_, sb_, dr_, dg_, db_, sa_, dest)						\
	} else if (tglblend_brighten){														\
		GLuint s_ = (source);																\
		GLuint d_ = (dest);																\
		GLuint sr_ = GET_REDDER(s_), sg_ = GET_GREENER(s_), sb_ = GET_BLUEER(s_);			\
		GLuint dr_ = GET_REDDER(d_), dg_ = GET_GREENER(d_), db_ = GET_BLUEER(d_);			\
		TGL_BLEND_BRIGHTEN(sr_, sg_, sb_, dr_, dg_, db_, dest)								\
	} else {																				\
	{																					\
	GLuint sr, sg, sb, dr, dg, db;														\
	GLuint sa = (srcalpha);																\
	{	GLuint temp = source;															\
	sr = GET_REDDER(temp); sg = GET_GREENER(temp); sb = GET_BLUEER(temp);				\
	temp = dest;																		\
	dr = GET_REDDER(temp); dg = GET_GREENER(temp); db = GET_BLUEER(temp);}				\
		TGL_BLEND_FACTOR(sfactor, sr, sg, sb, sr, sg, sb, dr, dg, db, sa)				\
		TGL_BLEND_FACTOR(dfactor, dr, dg, db, sr, sg, sb, dr, dg, db, sa)				\
		TGL_BLEND_SWITCH_CASE(sr,sg,sb,dr,dg,db,dest)									\
	}																					\
	}																					\
}

#define TGL_BLEND_FUNC_RGB(rr, gg, bb, srcalpha, dest){									\
	if (tglblend_alpha){															\
		GLuint sa_ = (srcalpha);															\
		GLuint d_ = (dest);																\
		GLuint sr_ = (rr) & COLOR_MASK, sg_ = (gg) & COLOR_MASK, sb_ = (bb) & COLOR_MASK;	\
		GLuint dr_ = GET_REDDER(d_), dg_ = GET_GREENER(d_), db_ = GET_BLUEER(d_);			\
		TGL_BLEND_ALPHA_ADD(sr_, sg_, sb_, dr_, dg_, db_, sa_, dest)						\
	} else if (tglblend_brighten){														\
		GLuint d_ = (dest);																\
		GLuint sr_ = (rr) & COLOR_MASK, sg_ = (gg) & COLOR_MASK, sb_ = (bb) & COLOR_MASK;	\
		GLuint dr_ = GET_REDDER(d_), dg_ = GET_GREENER(d_), db_ = GET_BLUEER(d_);			\
		TGL_BLEND_BRIGHTEN(sr_, sg_, sb_, dr_, dg_, db_, dest)								\
	} else {																				\
	{																					\
		GLuint sr = rr & COLOR_MASK, sg = gg & COLOR_MASK, sb = bb & COLOR_MASK, dr, dg, db;	\
		GLuint sa = (srcalpha);															\
		{GLuint temp = dest;															\
		dr = GET_REDDER(temp); dg = GET_GREENER(temp); db = GET_BLUEER(temp);}			\
		TGL_BLEND_FACTOR(sfactor, sr, sg, sb, sr, sg, sb, dr, dg, db, sa)				\
		TGL_BLEND_FACTOR(dfactor, dr, dg, db, sr, sg, sb, dr, dg, db, sa)				\
		TGL_BLEND_SWITCH_CASE(sr,sg,sb,dr,dg,db,dest)									\
	}																					\
	}																					\
}

#else
#define TGL_BLEND_VARS /* a comment */
#define TGL_ALPHA_BYTE(a) (((a) >> 16) & 0xff)
#define TGL_BLEND_FUNC(source, srcalpha, dest){dest = FB_PIXEL(source);}
#define TGL_BLEND_FUNC_RGB(rr, gg, bb, srcalpha, dest){dest = FB_PIXEL(RGB_TO_PIXEL(rr,gg,bb));}
#endif

typedef struct {

    GLushort *zbuf;
    PIXEL *pbuf;
    PIXEL *current_texture;

    GLuint current_smask, current_tmask;
    GLint current_tshift;

	/* point size*/
    GLfloat pointsize;

    /* opengl polygon stipple*/

#if TGL_FEATURE_POLYGON_STIPPLE == 1
    GLubyte stipplepattern[TGL_POLYGON_STIPPLE_BYTES];
    GLuint dostipple;
#endif
	GLenum blendeq, sfactor, dfactor;
    GLint enable_blend;
    GLint xsize,ysize;
    GLint linesize; /* line size, in bytes */
    /* depth */
    GLint depth_test;
    GLint depth_write;
    GLubyte frame_buffer_allocated;
} ZBuffer;

typedef struct {
  GLint x,y,z;     /* integer coordinates in the zbuffer */
  GLint s,t;       /* coordinates for the mapping */
  GLint r,g,b;     /* color indexes */
  GLint a;         /* alpha, left-aligned like the colour channels */

  GLfloat sz,tz;   /* temporary coordinates for mapping */
} ZBufferPoint;

/* zgl.h owns GLImage; the rasterizer only ever needs to be handed one. */
struct GLImage;

/* zbuffer.c */

ZBuffer *ZB_open(int xsize,int ysize,int mode,

		 void *frame_buffer);

void ZB_close(ZBuffer *zb);

void ZB_resize(ZBuffer *zb,void *frame_buffer,GLint xsize,GLint ysize);
void ZB_clear(ZBuffer *zb,GLint clear_z,GLint z,
	      GLint clear_color,GLint r,GLint g,GLint b);
/* linesize is in BYTES */
void ZB_copyFrameBuffer(ZBuffer *zb,void *buf,GLint linesize);

/* zdither.c */

/* zline.c */

void ZB_plot(ZBuffer *zb,ZBufferPoint *p);
void ZB_line(ZBuffer *zb,ZBufferPoint *p1,ZBufferPoint *p2);
void ZB_line_z(ZBuffer * zb, ZBufferPoint * p1, ZBufferPoint * p2);

/* ztriangle.c */

/* Implemented in texture.c, where the GLImage it reads is defined. */
void ZB_setTexture(ZBuffer *zb, const struct GLImage *im);

void ZB_fillTriangleFlat(ZBuffer *zb,
		 ZBufferPoint *p1,ZBufferPoint *p2,ZBufferPoint *p3);

void ZB_fillTriangleFlatNOBLEND(ZBuffer *zb,
		 ZBufferPoint *p1,ZBufferPoint *p2,ZBufferPoint *p3);

void ZB_fillTriangleSmooth(ZBuffer *zb,
		   ZBufferPoint *p1,ZBufferPoint *p2,ZBufferPoint *p3);

void ZB_fillTriangleSmoothNOBLEND(ZBuffer *zb,
		   ZBufferPoint *p1,ZBufferPoint *p2,ZBufferPoint *p3);

void ZB_fillTriangleMapping(ZBuffer *zb,
			   ZBufferPoint *p1,ZBufferPoint *p2,ZBufferPoint *p3);

void ZB_fillTriangleMappingNOBLEND(ZBuffer *zb,
				 ZBufferPoint *p1,ZBufferPoint *p2,ZBufferPoint *p3);
void ZB_fillTriangleMappingPerspective(ZBuffer *zb,
                    ZBufferPoint *p0,ZBufferPoint *p1,ZBufferPoint *p2);

void ZB_fillTriangleMappingPerspectiveNOBLEND(ZBuffer *zb,
                    ZBufferPoint *p0,ZBufferPoint *p1,ZBufferPoint *p2);

typedef void (*ZB_fillTriangleFunc)(ZBuffer  *,
	    ZBufferPoint *,ZBufferPoint *,ZBufferPoint *);

/* memory.c */
#if TGL_FEATURE_CUSTOM_MALLOC == 1
void gl_free(void *p);
void *gl_malloc(GLint size);
void *gl_zalloc(GLint size);
#else
#include<string.h>
#include<stdlib.h>
static void gl_free(void* p) { free(p); }
static void* gl_malloc(GLint size) { return malloc(size); }
static void* gl_zalloc(GLint size) { return calloc(1, size); }
#endif

#endif /* _tgl_zbuffer_h_ */
