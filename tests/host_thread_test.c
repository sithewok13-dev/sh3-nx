/* Threads' own memory (src/runtime/host.c): the game starts and ends threads as it plays, and each one's
 * alternate signal stack must go when it ends. Built with ASan and LeakSanitizer by
 * tests/run-host-thread-test.sh, whose leak check at exit fails the run if one stays. */
#include "../src/runtime/host.c"
#include <stdarg.h>
#include <stdatomic.h>

ptrdiff_t g_xbox_mem_offset;
void rt_log(const char *fmt, ...) { (void)fmt; }
_Noreturn void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    abort();
}

static atomic_int done;
static void returns(void *arg) { (void)arg; atomic_fetch_add(&done, 1); }
static void exits(void *arg) { (void)arg; atomic_fetch_add(&done, 1); host_thread_exit(); }

int main(void) {
    enum { N = 200 };
    for (int i = 0; i < N; i++) host_thread_start(i & 1 ? exits : returns, NULL, 1 << 20);
    while (atomic_load(&done) < N) usleep(1000);
    usleep(200000);  /* the last ones finish their exit (the threads are detached) */
    printf("  ok   %d threads started and ended, by returning and by host_thread_exit\n", N);
    puts("PASS (unless LeakSanitizer reports below)");
    return 0;
}
