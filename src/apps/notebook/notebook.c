/*
 * Opens the Math Visualizer and the eval window together.
 */
#include <btron/notebook.h>
#include <btron/app_menu.h>

WND *open_notebook_about_window(void) {
    return app_menu_create_about_dialog(
        "Math Visualizer", "数学帳",
        "Riemann on open. Up/Down reads BMF @PART. The bar edits that part.",
        "Eval posts Plot to this window. Part structure stays in the file.",
        300, 160);
}

WND *open_notebook_window(void) {
    WND *chat = open_notebook_chat_window();
    WND *viz = open_notebook_viz_window();
    (void)chat;
    return viz;
}
