/*
 * B-System Notebook. Two windows: the Math Visualizer and the eval
 * debug window. Picture programs travel on nb_port_post.
 */
#ifndef _BTRON_NOTEBOOK_H_
#define _BTRON_NOTEBOOK_H_

#include <btron/wnd.h>

WND *open_notebook_window(void);
WND *open_notebook_viz_window(void);
WND *open_notebook_chat_window(void);
WND *open_notebook_about_window(void);

/* Eval posts a Plot, Plot3D, or ParametricPlot. The visualizer draws it.
 * The post does not change the BMF part list. 0 on success, -1 otherwise. */
int nb_port_post(const char *program);

#endif
