/*
 * B-System BTRON3 — fontscript.h
 * FontScript paints a PostScript page. The published name is FontScript.
 * The name on the title is P-Script. Lowering is ps_forth.c on the one
 * FCode machine. This file is the page picture: path, fill, and show.
 */
#ifndef _BTRON_FONTSCRIPT_H_
#define _BTRON_FONTSCRIPT_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Render src into PNG files. One showpage writes png_path. Further pages
 * insert _2, _3, … before the extension. A page with no ink is skipped.
 * Returns the number of PNG files written, or -1 on failure (err set). */
int fs_render_ps(const char *ps_path, const char *png_path, char *err, size_t errn);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_FONTSCRIPT_H_ */
