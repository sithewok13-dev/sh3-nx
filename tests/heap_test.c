/* The guest heap (src/runtime/rt_core.c): galloc/gfree, and a block the game frees twice. Its save code frees one
 * 24-byte block twice once a second save file exists (save, restart, save again, load); Windows' heap ignores
 * that, and here it was fatal ("bad guest heap pointer"), ending the load. A pointer that was never a block must
 * still be fatal. tests/run-heap-test.sh links rt_core.c with the stubs below. */
#include "../src/runtime/rt.h"
#include "../src/runtime/host.h"
#include <setjmp.h>
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define ARENA (512u << 20)  /* past HEAP_LO (0x10000000), reserved, touched only where used */
uint64_t host_arena_bytes = ARENA;
void *host_arena_reserve(void) { return mmap(NULL, ARENA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); }
void host_arena_commit(uint32_t va, uint32_t len) { (void)va; (void)len; }
void host_backtrace(int fd) { (void)fd; }
void host_crash_handlers(void (*fn)(uintptr_t)) { (void)fn; }
HostThread *host_thread_start(void (*fn)(void *), void *arg, size_t stack) { (void)fn; (void)arg; (void)stack; return NULL; }
void rt_thread_init_main(uint32_t s) { (void)s; }
int recomp_dispatch_init(void) { return 0; }
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t ee_lookup_manual(uint32_t va) { (void)va; return NULL; }
int launcher_run(void) { return 0; }
void xbe_entry_point(void) {}
void game_init(void) {}  /* sh3-nx rt_core.c also calls these */
void host_use_single_core(int core) { (void)core; }
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
static void nothing(void) {}
BRIDGE_REG(nothing, "nothing");  /* rt_core.c looks bridges up in their section: one, so the section exists */

static int failures;
static void check(const char *what, int ok) {
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

#undef main
int main(void) {
    g_xbox_mem_offset = (ptrdiff_t)host_arena_reserve();
    uint32_t a = galloc(24), b = galloc(24);
    check("two blocks", a && b && a != b && gsize(a) == 24);
    gfree(a);
    gfree(a);  /* the game's double free: ignored, as Windows does */
    check("a block freed twice is let go", 1);
    uint32_t c = galloc(100);
    gfree(b);
    check("the heap carries on after it", c && galloc(24) != 0);
    pid_t pid = fork();
    if (pid == 0) { gfree(c + 8); _exit(0); }  /* inside a live block: never a block of its own */
    int st = 0;
    waitpid(pid, &st, 0);
    check("a pointer that was never a block is still fatal", !(WIFEXITED(st) && WEXITSTATUS(st) == 0));
    puts(failures ? "FAIL" : "PASS");
    return failures != 0;
}
