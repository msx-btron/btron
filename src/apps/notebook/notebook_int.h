#ifndef NOTEBOOK_INT_H
#define NOTEBOOK_INT_H

#include <stdint.h>

#define NB_SURFACE 0
#define NB_CURVE   1
#define NB_ORBIT   2
#define NB_PARTS   6
#define NB_EXPR    192
#define NB_NAME    64

/* Frame matches the Synth Visualizer in src/media/dsp/dsp_window.c. */
#define NB_WND_W   760
#define NB_WND_H   520
#define NB_MENU_H  21
#define NB_TOP_H   38
#define NB_BOT_H   88

typedef struct NbPart {
    const char *tag;
    const char *formula;
    const char *expr;
    int kind;
    float x0, x1, y0, y1;
} NbPart;

typedef struct NbStation {
    const char *file;
    const char *roman;
    const char *disc;
    const char *title;
    int npart;
    NbPart part[NB_PARTS];
} NbStation;

extern const int nb_station_count;
extern const int nb_riemann_index;
extern const NbStation nb_stations[];

typedef struct NbCx {
    double re, im;
} NbCx;

/* 0 on success. On failure err receives a short message. */
int nb_cx_eval(const char *expr, double x, double y, NbCx *out, char *err, int err_n);

/* Height used by the picture. Signed when the value is real. */
double nb_cx_height(NbCx v);

typedef struct NbDraw {
    int kind;
    char expr[NB_EXPR];
    char formula[NB_EXPR];
    float x0, x1, y0, y1;
} NbDraw;

typedef struct NbView {
    int id;
    int npart;
    char roman[16];
    char title[96];
    char name[NB_PARTS][NB_NAME];
    char expr[NB_PARTS][NB_EXPR];
    char formula[NB_PARTS][NB_EXPR];
    int kind[NB_PARTS];
    float x0[NB_PARTS], x1[NB_PARTS], y0[NB_PARTS], y1[NB_PARTS];
} NbView;

/* 0 when the text has a part list. Names come from (* @PART n name *). */
int nb_parse_bmf(const char *text, NbView *v);

/* 1 when src is one Plot, Plot3D, or ParametricPlot. 0 when it is not a
 * picture. -1 when it starts like a picture and is not well formed. */
int nb_parse_picture(const char *src, NbDraw *d, char *err, int err_n);

void nb_session_open(void);
int nb_station_index(void);
int nb_part_index(void);
int nb_part_count(void);
const char *nb_part_name(void);
const char *nb_part_expr(void);
const char *nb_part_formula(void);
const char *nb_station_roman(void);
const char *nb_station_title(void);
int nb_station_no(void);
const char *nb_last_error(void);
int nb_picture_gen(void);

void nb_step_station(int dir);
void nb_step_part(int dir);

const char *nb_bar_text(void);
void nb_bar_type(char c);
void nb_bar_back(void);
void nb_bar_reset(void);
int nb_bar_commit(char *err, int err_n);
int nb_commit_text(const char *text, char *err, int err_n);

/* Picture programs from the eval window. Does not change @PARTS or names. */
int nb_port_post(const char *program);
int nb_debug_active(void);
void nb_debug_clear(void);
void nb_paint_spec(NbDraw *out);

int nb_reload(char *err, int err_n);
int nb_load_path(const char *path, char *msg, int msg_n);

#define NB_REPL_NUM     1
#define NB_REPL_PICTURE 2
#define NB_REPL_DEF     3
#define NB_REPL_LOAD    4
#define NB_REPL_ERR     5

typedef struct NbRepl {
    int kind;
    char text[NB_EXPR];
} NbRepl;

int nb_repl_line(const char *line, NbRepl *out);
void nb_repl_boot(void);
int nb_import_src(const char *src, char *msg, int msg_n);

void nb_wake_viz(void);

#endif
