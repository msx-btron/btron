#ifndef __TS_BPK_H__
#define __TS_BPK_H__

#include <kernel/typedef.h>
#include <kernel/errno.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ================================================================ TRON code */

#define TC_TAB		0x0009
#define TC_NL		0x000A
#define TC_FF		0x000C
#define TC_CR		0x000D
#define TC_LANG		0xFE00		/* FE21..FE7E, FE80..FEFE: to plane n (FE21 is plane 1) */
#define TC_SPEC		0xFF00		/* above it, a word starts a segment */
#define TC_GETA		0x222E		/* 〓 in plane 1 */
#define UC_GETA		0x3013		/* 〓 in Unicode, for a character with none */

IMPORT UINT bpk_tron_ucs( UINT ch, INT *p_plane );

#define BPK_TRON_NOUCS	(-1)
IMPORT INT  bpk_tron_chars( UINT ch, INT *p_plane, UINT out[2] );

IMPORT INT  bpk_ucs_tron( UINT cp, UH *out, INT max, INT *p_plane );

/* A TRON string of at most n characters, to its first 0, as UTF-8 */
IMPORT void bpk_tron_utf8( const UH *s, INT n, char *out, INT max );

/* A UTF-8 string as TRON characters, at most max, the rest 0; how many */
IMPORT INT  bpk_utf8_tron( const char *s, UH *out, INT max );

IMPORT INT  bpk_utf8( UINT cp, char *out );		/* bytes written, at most 4 */

/* The letters with a mark that have a place of their own: letter, mark, code */
IMPORT const UINT bpk_tron_seq[][3];
IMPORT const INT  bpk_tron_nseq;

/* ================================================================ LH5 */

#define LH5_DICBIT	13		/* an 8 KB window */
#define LH5_MAXMATCH	256
#define LH5_THRESHOLD	3
#define LH5_NC		510		/* 256 literals and the lengths 3..256 */
#define LH5_NT		19		/* the code lengths of the code lengths */
#define LH5_NP		14		/* the distances, as their bit counts */
#define LH5_NPT		19

typedef struct {
	const UB	*in;
	UINT		inlen, inpos;
	UINT		over;		/* bytes wanted past the end of the input */
	UINT		bitbuf;		/* 16 bits, the next to come at the top */
	UINT		subbitbuf;
	INT		bitcount;
	UINT		blocksize;
	BOOL		bad;
	UH		left[2 * LH5_NC - 1];
	UH		right[2 * LH5_NC - 1];
	UH		c_table[4096];
	UH		pt_table[256];
	UB		c_len[LH5_NC];
	UB		pt_len[LH5_NPT];
} BPKLH5;

IMPORT INT lh5_decode( BPKLH5 *z, const UB *in, UINT inlen, UB *out, UINT outlen );

/* Segment ids */
#define TS_INFO		0xFFE0		/* 管理情報 */
#define TS_TEXT		0xFFE1		/* 文章開始 */
#define TS_TEXTEND	0xFFE2
#define TS_FIG		0xFFE3		/* 図形開始 */
#define TS_FIGEND	0xFFE4
#define TS_IMAGE	0xFFE5		/* 画像 */
#define TS_VOBJ		0xFFE6		/* 仮身 */
#define TS_DFUSEN	0xFFE7		/* 指定付箋 */
#define TS_FFUSEN	0xFFE8		/* 機能付箋 */
#define TS_SFUSEN	0xFFE9		/* 設定付箋 */
#define TS_TPAGE	0xFFA0		/* 文章: ページ割付け */
#define TS_TRULER	0xFFA1		/* 行書式 */
#define TS_TFONT	0xFFA2		/* 文字指定 */
#define TS_TCHAR	0xFFA3		/* 特殊文字 */
#define TS_TATTR	0xFFA4		/* 文字割付け */
#define TS_TSTYLE	0xFFA5		/* 文字修飾 */
#define TS_TVAR		0xFFAD		/* 変数参照 */
#define TS_TMEMO	0xFFAE		/* 文章メモ */
#define TS_TAPPL	0xFFAF		/* 文章アプリケーション */
#define TS_FPRIM	0xFFB0		/* 図形要素 */
#define TS_FDEF		0xFFB1		/* データ定義 */
#define TS_FGRP		0xFFB2		/* グループ */
#define TS_FMAC		0xFFB3		/* マクロ */
#define TS_FATTR	0xFFB4		/* 図形修飾 */
#define TS_FPAGE	0xFFB5		/* 図形ページ割付け */
#define TS_FMEMO	0xFFBE		/* 図形メモ */
#define TS_FAPPL	0xFFBF		/* 図形アプリケーション */
#define TS_EXT		0xFFFE		/* an id past FFFF follows */
#define TS_LONG		0xFFFF		/* as a length: a 32-bit length follows */

/* A segment's sub id: the high byte of its first word */
#define TS_SUB(w)	( ( (w) >> 8 ) & 0xFF )

/* The 指定付箋 (data of TS_DFUSEN), byte offsets */
#define DF_VIEW		0		/* RECT */
#define DF_CHSZ		8
#define DF_FRCOL	10		/* COLORs */
#define DF_CHCOL	14
#define DF_TBCOL	18
#define DF_PICT		22
#define DF_APPL		24		/* UH[3] */
#define DF_NAME		30		/* TC[16] */
#define DF_DLEN		62		/* UW */
#define DF_DATA		66

#define BPK_APPL_HI	0x8000		/* the first and last words of an application ID */
#define BPK_APPL_ARCHIVE 0xC003		/* the middle word of the archive's */

/* The global header, at DF_DATA */
#define BPK_GLOBALHEAD	30
#define GH_HEADTYPE	0		/* B */
#define GH_CHECKSUM	1		/* B: the sum of the bytes from GH_VERSION on */
#define GH_VERSION	2		/* H */
#define GH_CRC		4		/* H */
#define GH_NFILES	6		/* H */
#define GH_COMPMETHOD	8		/* H: BPK_LH0 or BPK_LH5 */
#define GH_TIME		10		/* W */
#define GH_FILESIZE	14		/* W */
#define GH_ORIGSIZE	18		/* W: the stream inflated */
#define GH_COMPSIZE	22		/* W: the stream as stored */
#define GH_EXTSIZE	26		/* W: the extension at the stream's start */

#define BPK_LH0		0		/* stored */
#define BPK_LH5		5

/* A local header, one for each real object, after the extension */
#define BPK_LOCALHEAD	96
#define LH_F_TYPE	0		/* UH */
#define LH_F_ATYPE	2		/* UH */
#define LH_NAME		4		/* TC[20] */
#define LH_ORIGID	44		/* H */
#define LH_COMPMETHOD	46		/* H */
#define LH_ORIGSIZE	48		/* W */
#define LH_COMPSIZE	52		/* W */
#define LH_RESERVE	56		/* H[4] */
#define LH_F_NLINK	64		/* H */
#define LH_CRC		66		/* H */
#define LH_F_SIZE	68		/* W */
#define LH_OFFSET	72		/* W: where the object's records start in the stream */
#define LH_F_NREC	76		/* W */
#define LH_F_LTIME	80		/* W */
#define LH_F_ATIME	84
#define LH_F_MTIME	88
#define LH_F_CTIME	92

/* A record header, before each record's bytes */
#define BPK_RECHEAD	8
#define RH_TYPE		0		/* H */
#define RH_SUBTYPE	2		/* UH */
#define RH_SIZE		4		/* W */

/* Record types */
#define BPK_RT_LINK	0		/* a link record */
#define BPK_RT_TAD	1
#define BPK_RT_EXEC	8		/* 実行機能付箋 */

/* A link record: its target is the object of local header LK_F_ID */
#define BPK_LINKREC	52
#define LK_FS_NAME	0		/* TC[20] */
#define LK_F_ID		40		/* UH, from 0 */
#define LK_ATR		42		/* UH[5] */

/* An entry of a 実行機能付箋 record: 96 bytes, then its data */
#define BPK_EXECHEAD	0x60
#define EX_APPL		0x18		/* UH[3] */
#define EX_NAME		0x1E		/* TC[16] */
#define EX_TYPE		0x3E		/* TC[16] */
#define EX_DLEN		0x5E		/* UH */

typedef struct {
	UINT	headtype, checksum, version, crc, nfiles, method;
	UINT	time, filesize, origsize, compsize, extsize;
} BPKGHEAD;

typedef struct {
	UINT	f_type, f_atype;
	UH	name[20];
	INT	origid, compmethod;
	UINT	origsize, compsize;
	UINT	f_nlink, crc, f_size, offset, f_nrec;
	UINT	f_ltime, f_atime, f_mtime, f_ctime;
} BPKLHEAD;

IMPORT void bpk_ghead_get( const UB *p, BPKGHEAD *h );
IMPORT void bpk_ghead_put( const BPKGHEAD *h, UB *p );
IMPORT UINT bpk_ghead_sum( const UB *p );
IMPORT void bpk_lhead_get( const UB *p, BPKLHEAD *h );
IMPORT void bpk_lhead_put( const BPKLHEAD *h, UB *p );

typedef struct {
	UH		type, sub;
	UINT		size;
	const UB	*data;		/* into the stream */
} BPKREC;

/* What a 実行機能付箋 said */
typedef struct {
	UH		appl[3];
	INT		wl, wt, wr, wb;		/* the window, when the data had it */
	BOOL		haswin;
	UINT		bgraw;			/* its background COLOR */
	BOOL		hasbg;
	INT		sv[50];			/* マイクロスクリプト's $SV */
	BOOL		hassv;
} BPKEXEC;

typedef struct {
	BPKLHEAD	head;
	char		name[128];		/* UTF-8 */
	BPKREC		*rec;			/* head.f_nrec of them */
	INT		nrec;
	INT		nlink;
	INT		*link;			/* each link record's target, a file index; -1 none */
	INT		nexec;
	BPKEXEC		*exec;
	INT		ntad;			/* TAD records */
} BPKFILE;

typedef struct {
	const UB	*raw;			/* the archive file, as given */
	UINT		rawlen;
	char		name[64];		/* the 指定付箋's name */
	BPKGHEAD	head;
	UINT		nfiles, method, origsize, compsize, extsize;
	UB		*plain;			/* the stream inflated */
	UINT		plainlen;
	BPKFILE		*file;
	INT		root;			/* the file the archive opens on */

	BOOL		hasroot;
	UINT		rootattr;		/* the link's attr: BPK_V_* */
	INT		rootview[4];		/* its box: left, top, right, bottom */
	UINT		rootchsz;		/* its CHSIZE, as written (bpk_chsize_pt) */
	UINT		rootcol[4];		/* frcol, chcol, tbcol, bgcol: COLOR as written */
} BPKARC;

/* What a link's attr leaves out of its frame, and whether it opens by itself */
#define BPK_V_NONAME	0x0001
#define BPK_V_NORELN	0x0002
#define BPK_V_NOTYPE	0x0004
#define BPK_V_NOTIME	0x0008
#define BPK_V_NOPICT	0x0040
#define BPK_V_NOFDISP	0x0080
#define BPK_V_AUTEXE	0x4000

IMPORT INT  bpk_chsize_pt( UINT chsize );

IMPORT ER   bpk_parse( BPKARC *a, const UB *raw, UINT rawlen, char *err, INT errmax );
IMPORT void bpk_free( BPKARC *a );

/* The program id (and name) a 実行機能付箋's application ID names, or NULL */
IMPORT const char *bpk_appl_prog( const UH *appl, const char **p_name );

typedef struct {
	char	*s;
	INT	n, max;
	BOOL	fail;			/* an allocation failed: the text is short */
} BPKBUF;

IMPORT void bpk_buf_init( BPKBUF *b );
IMPORT void bpk_buf_free( BPKBUF *b );
IMPORT void bpk_buf_putn( BPKBUF *b, const char *s, INT n );
IMPORT void bpk_buf_puts( BPKBUF *b, const char *s );
IMPORT void bpk_buf_putc( BPKBUF *b, char c );
IMPORT void bpk_buf_printf( BPKBUF *b, const char *fmt, ... ) __attribute__((format(printf, 2, 3)));
IMPORT void bpk_buf_xml( BPKBUF *b, const char *s );	/* escaped for XML */
IMPORT void bpk_buf_json( BPKBUF *b, const char *s );	/* escaped for a JSON string */
IMPORT void bpk_buf_cp( BPKBUF *b, UINT cp );		/* one character, UTF-8 */
IMPORT void bpk_buf_num( BPKBUF *b, INT milli );	/* a number kept in thousandths */

#define BPK_CMAP_MAX	256

typedef struct {
	/* the UUID (36 characters) of the n-th link record's target; NULL none */
	const char *(*link_target)( void *ctx, INT n );
	/* a new UUID for a virtual object */
	void (*new_vobjid)( void *ctx, char *out37 );
	/* the n-th picture of the record as PNG, to keep as "_<recno>_<n>.png" */
	ER (*picture)( void *ctx, INT recno, INT n, const UB *png, INT len );
	void	*ctx;
} BPKHOOK;

#define BPK_SKIP_KINDS	32
typedef struct {
	UINT	id;			/* segment id and sub id: 0xFFA2 << 8 | sub */
	UINT	count;
} BPKSKIP;

typedef struct {
	const BPKHOOK	*hook;
	INT		recno;			/* the record being converted */
	INT		linkno;			/* the object's link records used so far */
	INT		nimage;
	INT		plane;
	UINT		cmap[BPK_CMAP_MAX];
	INT		ncmap;
	BPKSKIP		skip[BPK_SKIP_KINDS];	/* counted over every record converted */
	INT		nskip;
	UINT		nskipped;
	ER		er;			/* the first error a hook gave */
} BPKCONV;

IMPORT void bpk_conv_init( BPKCONV *cv, const BPKHOOK *hook );

/* The records of another object follow: its link records are counted from 0 */
IMPORT void bpk_conv_object( BPKCONV *cv );

IMPORT ER   bpk_tad_to_xml( BPKCONV *cv, const char *name, const char *self, INT recno,
			    const UB *rec, UINT len, BPKBUF *out );

/* The colour map a TAD record defines, as COLORs; how many */
IMPORT INT  bpk_tad_cmap( const UB *rec, UINT len, UINT *cmap, INT max );

/* Whether a TAD record is a figure (its first segment starts one) */
IMPORT BOOL bpk_tad_is_fig( const UB *rec, UINT len );

IMPORT BOOL bpk_tad_is_doc( const UB *rec, UINT len );

IMPORT void bpk_colour( UINT raw, const UINT *cmap, INT ncmap, char out[8] );

/* ---------------------------------------------------------------- PNG */

IMPORT UB  *bpk_png_encode( const UINT *px, INT w, INT h, BOOL alpha, INT *p_len );

/* A picture segment's compac: how its planes are kept */
#define BPK_NOCOMPAC	0
#define BPK_MHCOMPAC	1		/* CCITT T.4, one-dimensional */
#define BPK_MR2COMPAC	2		/* T.4 two-dimensional, k = 2 */
#define BPK_MR4COMPAC	3		/* and k = 4 */

IMPORT INT  bpk_fax_decode( const UB *in, UINT inlen, BOOL mr, INT w, INT h, UB *out, UINT rowbytes );

#ifdef __cplusplus
}
#endif
#endif /* __TS_BPK_H__ */
