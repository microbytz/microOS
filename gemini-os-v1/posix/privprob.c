#include <gemini/gemini.h>

int main(int argc, char **argv) {
    char c, own[GK_PRIVATE_PATH_SIZE];
    if (argc != 2 || gk_private_dir(own, sizeof(own)) < 0) return 1;
    if (gk_open(argv[1], GK_OPEN_READ) >= 0) return 2;
    // A descriptor passed by a different executable cannot bypass the check.
    if (gk_read(0, &c, 1) > 0) return 3;
    return 0;
}
