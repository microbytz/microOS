// Real POSIX-style file ops test: open/write/seek/read/close through the
// fd table — creates a file under /APPDATA, writes, seeks, reads back.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "glibc_min.h"

int main(void) {
    int fd = open("TEST.TXT", O_WRONLY | O_CREAT | O_TRUNC);
    printf("open for write -> fd=%d\n", fd);
    if (fd < 0) return 1;
    int w = write(fd, "hello posix files\n", 18);
    printf("wrote %d bytes\n", w);
    close(fd);

    fd = open("TEST.TXT", O_RDONLY);
    printf("open for read -> fd=%d\n", fd);
    if (fd < 0) return 1;
    char buf[64];
    int n = read(fd, buf, sizeof(buf) - 1);
    buf[n < 0 ? 0 : n] = 0;
    printf("read %d: '%s'\n", n, buf);

    // seek + append-style hole test
    int off = lseek(fd, 4, SEEK_SET);
    printf("lseek(4) -> %d\n", off);
    n = read(fd, buf, 6);
    buf[n < 0 ? 0 : n] = 0;
    printf("after seek read %d: '%s'\n", n, buf);
    close(fd);
    printf("DONE\n");
    return 0;
}
