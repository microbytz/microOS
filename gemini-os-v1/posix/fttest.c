// fttest.c — fork() + pthreads end-to-end:
//   fork() clones the address space; child/parent verify independent memory.
//   pthread_create runs a real second stack sharing the same globals.
int printf(const char*, ...);
int getpid(void);
int fork(void);
int usleep(unsigned);
void exit(int);
int waitpid(int pid, int* status, int options);

typedef unsigned pthread_t;
typedef struct { void* stack; unsigned stack_size; } pthread_attr_t;
int pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int pthread_join(pthread_t, void**);
void pthread_exit(void*);

static int fails = 0;
static void check(int ok, const char* n) {
    printf("FT: %s %s\n", n, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

// Shared globals — the thread must see writes both ways.
static volatile int shared_flag, shared_val;

static void* worker(void* arg) {
    shared_val = (int)arg * 10;        // write into the shared address space
    shared_flag = 1;                   // signal the main thread
    return (void*)0x1234;              // join must receive this
}

int main(void) {
    printf("FT: start\n");

    // ---- fork ----
    int local = 111;
    int pid = fork();
    if (pid == 0) {
        // Child: private copy — mutating must not touch the parent.
        local = 999;
        printf("FT: child pid=%d local=%d\n", getpid(), local);
        exit(7);                        // parent must reap exactly 7
    } else if (pid > 0) {
        printf("FT: parent forked child=%d\n", pid);
        int status = -1;
        int r = waitpid(pid, &status, 0);
        check(local == 111, "parent memory independent");
        check(r == pid && status == 7, "reaped child code 7");
    } else {
        check(0, "fork failed");
    }

    // ---- threads ----
    shared_flag = 0; shared_val = 0;
    pthread_t t;
    int rc = pthread_create(&t, 0, worker, (void*)42);
    check(rc == 0, "pthread_create");
    if (rc == 0) {
        void* rv = 0;
        pthread_join(t, &rv);
        check(shared_flag == 1, "thread wrote shared flag");
        check(shared_val == 420, "shared memory visible");
        check(rv == (void*)0x1234, "join return value");
    }

    printf("FT: %s\n", fails ? "FAILURES" : "done");
    return fails ? 1 : 0;
}
