// uname — system identification
#include "stdio.h"
#include "string.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    int all = (argc > 1 && argv[1][0] == '-' && argv[1][1] == 'a');
    printf(all ? "GeminiOS gemini i386 Gemini_OS 1.0\n" : "GeminiOS\n");
    return 0;
}
