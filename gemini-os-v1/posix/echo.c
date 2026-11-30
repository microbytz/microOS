// Interactive stdin test: prompt, read a line, echo it back. Proves
// read(0) -> keyboard -> process stdin ring end to end.
#include "stdio.h"
#include "string.h"

int main(void) {
    printf("isatty(0)=%d isatty(3)=%d\n", isatty(0), isatty(3));
    printf("type something> ");
    char line[128];
    if (fgets(line, sizeof(line), stdin)) {
        // strip newline for display
        int n = strlen(line);
        if (n && line[n - 1] == '\n') line[--n] = 0;
        printf("you typed: '%s' (%d chars)\n", line, n);
    }
    return 0;
}
