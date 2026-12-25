#include <gemini/gemini.h>
#include <unistd.h>
#include <sys/wait.h>

static void report(const char *s) {
    unsigned n = 0;
    while (s[n]) ++n;
    gk_write(1, s, n);
}
int main(void) {
    char dir[GK_PRIVATE_PATH_SIZE], path[64], c = 0;
    if (gk_private_dir(dir, sizeof(dir)) < 0) goto fail;
    unsigned n = 0;
    while (dir[n] && n < sizeof(path) - 10) { path[n] = dir[n]; ++n; }
    const char suffix[] = "/DATA.TXT";
    for (unsigned j = 0; j < sizeof(suffix); ++j) path[n + j] = suffix[j];
    int fd = gk_open(path, GK_OPEN_WRITE | GK_OPEN_CREATE | GK_OPEN_TRUNC);
    if (fd < 0 || gk_write(fd, "X", 1) != 1) goto fail;
    gk_close(fd);
    fd = gk_open(path, GK_OPEN_READ);
    if (fd < 0 || gk_read(fd, &c, 1) != 1 || c != 'X') goto fail;
    gk_seek(fd, 0, GK_SEEK_SET);
    int child = spawn3("/APPS/PRIVPROB.ELF", path, fd, -1, -1);
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) < 0 ||
        !WIFEXITED(status) || WEXITSTATUS(status)) goto fail;
    gk_close(fd);
    report("PRIVTEST:passed\n");
    return 0;
fail:
    report("PRIVTEST:failed\n");
    return 1;
}
