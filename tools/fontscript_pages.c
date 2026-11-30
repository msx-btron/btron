/*
 * Host painter for FontScript. Reads one .ps file and writes PNG pages.
 *   fontscript-pages doc/ps/sample.ps img/screens/FontScript_sample.png
 */
#include <btron/fontscript.h>
#include <stdio.h>

int main(int argc, char **argv) {
    char err[160];
    int n;
    if (argc != 3) {
        fprintf(stderr, "usage: %s file.ps out.png\n", argv[0] ? argv[0] : "fontscript-pages");
        return 2;
    }
    err[0] = '\0';
    n = fs_render_ps(argv[1], argv[2], err, sizeof(err));
    if (n < 0) {
        fprintf(stderr, "fontscript: %s\n", err[0] ? err : "failed");
        return 1;
    }
    printf("fontscript wrote %d page%s from %s\n", n, n == 1 ? "" : "s", argv[1]);
    return 0;
}
