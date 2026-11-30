// renametest.c — exercises SYS_RENAME: basic rename, content preservation,
// POSIX replace-over-existing, and the error path for a missing source.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

static int read_all(const char* p, char* buf, int cap) {
    int fd = open(p, O_RDONLY);
    if (fd < 0) return -1;
    int n = read(fd, buf, cap - 1);
    close(fd);
    if (n >= 0) buf[n] = 0;
    return n;
}

static int write_all(const char* p, const char* s) {
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return -1;
    int n = write(fd, s, strlen(s));
    close(fd);
    return n;
}

int main(void) {
    const char* tmp  = "/APPDATA/RTMP.TXT";
    const char* done = "/APPDATA/RDONE.TXT";
    const char* over = "/APPDATA/ROVER.TXT";
    char buf[64];
    int fails = 0;

    unlink(tmp); unlink(done); unlink(over);   // clean slate

    if (write_all(tmp, "renamed ok") < 0) { printf("RN: setup write failed\n"); return 1; }
    if (rename(tmp, done) != 0) { printf("RN: rename failed\n"); return 1; }
    if (access(tmp, 0) == 0) { printf("RN: src still exists\n"); fails++; }
    if (read_all(done, buf, sizeof(buf)) < 0 || strcmp(buf, "renamed ok")) {
        printf("RN: content lost\n"); fails++;
    } else {
        printf("RN: rename ok, content = '%s'\n", buf);
    }

    // POSIX replace: rename onto an existing file must overwrite it.
    if (write_all(over, "old") < 0) { printf("RN: setup2 write failed\n"); return 1; }
    if (rename(done, over) != 0) { printf("RN: replace rename failed\n"); fails++; }
    else if (read_all(over, buf, sizeof(buf)) < 0 || strcmp(buf, "renamed ok")) {
        printf("RN: replace lost content\n"); fails++;
    } else {
        printf("RN: replace ok, content = '%s'\n", buf);
    }

    // Missing source must fail.
    if (rename("/APPDATA/NOPE.TXT", "/APPDATA/X.TXT") == 0) {
        printf("RN: rename of missing file succeeded?!"); fails++;
    } else {
        printf("RN: ENOENT path ok\n");
    }

    // Long names (FS_MAX_NAME=64 now): 40-char name must create, read, rename.
    const char* long1 = "/APPDATA/A_VERY_LONG_FILENAME_FOR_TESTING.DAT";
    const char* long2 = "/APPDATA/ANOTHER_EVEN_LONGER_FILENAME_HERE.XYZ";
    unlink(long1); unlink(long2);
    if (write_all(long1, "longname") < 0) {
        printf("RN: long-name create failed\n"); fails++;
    } else if (rename(long1, long2) != 0) {
        printf("RN: long-name rename failed\n"); fails++;
    } else if (read_all(long2, buf, sizeof(buf)) < 0 || strcmp(buf, "longname")) {
        printf("RN: long-name content lost\n"); fails++;
    } else {
        printf("RN: 40-char name ok\n");
    }
    unlink(long2);

    // Over-limit name (70 chars > 63) must be rejected, not truncated.
    if (write_all("/APPDATA/THIS_NAME_IS_DEFINITELY_WAY_TOO_LONG_FOR_ANY_FS_SIXTYFOUR_OK.TXT", "x") >= 0) {
        printf("RN: 70-char name accepted?!\n"); fails++;
    } else {
        printf("RN: 70-char name rejected ok\n");
    }

    unlink(over);
    printf("RN: %s\n", fails ? "FAIL" : "done");
    return fails ? 1 : 0;
}
