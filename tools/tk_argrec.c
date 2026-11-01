/*
 * A stand-in program for the toolkit's "Test in game…" test (tools/testgame_test.py): writes its arguments, one per line, then the
 * working directory and the window variables it was given, to the end of the file named by TK_ARGREC_OUT (a line "run" first), and
 * exits. Built next to fk_toolkit.
 */
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <direct.h>
#define getcwd _getcwd
#else
#include <unistd.h>
#endif

int main(int argc, char** argv)
{
    const char* out = getenv("TK_ARGREC_OUT");
    const char* keys[] = { "PORT_WINDOW_POS", "SDL_WINDOW_ACTIVATE_WHEN_SHOWN" };
    char cwd[1024];
    FILE* f;
    int i;

    if (out == NULL || (f = fopen(out, "a")) == NULL) {
        return 1;
    }
    fprintf(f, "run\n");
    for (i = 0; i < argc; i++) {
        fprintf(f, "arg %s\n", argv[i]);
    }
    if (getcwd(cwd, sizeof(cwd)) != NULL) {
        fprintf(f, "cwd %s\n", cwd);
    }
    for (i = 0; i < 2; i++) {
        const char* v = getenv(keys[i]);
        fprintf(f, "env %s=%s\n", keys[i], v != NULL ? v : "");
    }
    fclose(f);
    return 0;
}
