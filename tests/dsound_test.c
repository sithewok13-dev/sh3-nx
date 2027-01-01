/* DirectSound buffer lifetimes (src/win32/dsound.c) without the game: the game's COM calls are made on a small
 * guest memory, and a guest heap that counts every block checks what each release gives back. Built with
 * ASan and LeakSanitizer by tests/run-dsound-test.sh. */
#include "../src/win32/dsound.c"
#include <sys/mman.h>

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS int g_fp_top;
int rt_trace;

void rt_log(const char *fmt, ...) { (void)fmt; }
_Noreturn void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    abort();
}
void rt_signal_event(uint32_t handle) { (void)handle; }
uint32_t rt_host_fn(const char *name, void (*fn)(void)) { (void)name, (void)fn; return 0xFE000000u; }

/* The guest heap: a bump allocator over 64 MB of guest memory; each block's size sits before it, and a freed
 * block is poisoned so that a read through it shows. */
#define ARENA (64u << 20)
static uint32_t top = 0x1000, live_blocks, live_bytes;
uint32_t galloc(uint32_t size) {
    uint32_t va = top + 16;
    top = (va + size + 15) & ~15u;
    if (top > ARENA) rt_fatal("test heap full");
    MEM32(va - 4) = size;
    memset(GPTR(va), 0, size);
    live_blocks++, live_bytes += size;
    return va;
}
void gfree(uint32_t va) {
    if (!va) return;
    uint32_t size = MEM32(va - 4);
    if (size == 0xDEADDEADu) rt_fatal("double free of %08X", va);
    memset(GPTR(va), 0xDD, size);
    MEM32(va - 4) = 0xDEADDEADu;
    live_blocks--, live_bytes -= size;
}
uint32_t com_vtable(const ComEntry *e, int n) { (void)e; return galloc(4 * n); }
uint32_t com_new(uint32_t vtable, uint32_t size) {
    uint32_t o = galloc(size);
    MEM32(o) = vtable;
    return o;
}

/* A stdcall from the guest: the arguments on its stack, a return address under them. */
static uint32_t stack_top;
static uint32_t call(void (*m)(void), int n, const uint32_t *a) {
    g_esp = stack_top - 4 * (n + 1);
    for (int i = 0; i < n; i++) MEM32(g_esp + 4 + 4 * i) = a[i];
    m();
    return g_eax;
}
#define CALL(m, ...) call(m, sizeof((uint32_t[]){__VA_ARGS__}) / 4, (uint32_t[]){__VA_ARGS__})

static int failures;
static void check(const char *what, int ok) {
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

static uint32_t wfx, desc, out, iid;
static uint32_t make_buffer(uint32_t bytes, uint32_t flags) {
    MEM32(desc + 4) = flags;
    MEM32(desc + 8) = bytes;
    MEM32(desc + 16) = wfx;
    CALL(ds_CreateSoundBuffer, 0, desc, out, 0);
    return MEM32(out);
}
static uint32_t query(uint32_t obj, uint32_t d1) {
    MEM32(iid) = d1;
    return CALL(b_QueryInterface, obj, iid, out) ? 0 : MEM32(out);
}
static int alive(uint32_t obj) { return buf_of(obj) != NULL; }

int main(void) {
    void *mem = mmap(NULL, ARENA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) return 2;
    g_xbox_mem_offset = (ptrdiff_t)mem;
    stack_top = ARENA - 64;
    SDL_SetHint(SDL_HINT_AUDIODRIVER, "dummy");
    CALL(DirectSoundCreate8, 0, galloc(4), 0);
    wfx = galloc(18), desc = galloc(36), out = galloc(4), iid = galloc(16);
    *(uint16_t *)GPTR(wfx) = 1;
    *(uint16_t *)GPTR(wfx + 2) = 2;
    MEM32(wfx + 4) = 22050;
    *(uint16_t *)GPTR(wfx + 14) = 16;
    uint32_t base_blocks = live_blocks, base_bytes = live_bytes;

    puts("a buffer, created and released");
    uint32_t b = make_buffer(64000, 0x10);
    check("it is alive, with its 64000 bytes in the guest heap", alive(b) && live_bytes - base_bytes >= 64000);
    check("one sound buffer counted", dsound_live() == 1);
    check("Release gives 0", CALL(b_Release, b) == 0);
    check("every block it took is back: sample memory and its three interfaces",
          live_blocks == base_blocks && live_bytes == base_bytes);
    check("no sound buffer counted", dsound_live() == 0);

    puts("3D interface released last");
    b = make_buffer(32000, 0x10);
    uint32_t b3 = query(b, 0x279AFA86u);
    check("the 3D interface is handed out", b3 != 0);
    check("releasing the buffer first leaves it alive (the 3D interface still holds it)",
          CALL(b_Release, b) == 1 && alive(b3));
    check("releasing the 3D interface then frees it", CALL(s3_Release, b3) == 0 && live_blocks == base_blocks);
    check("a late call through it finds no buffer (no crash, no other buffer's count)",
          CALL(s3_Release, b3) == 0 && CALL(s3_AddRef, b3) == 0);

    puts("a duplicate outliving its source");
    b = make_buffer(16000, 0x10);
    uint32_t src_mem = buf_of(b)->mem;
    MEM32(src_mem + 100) = 0x12345678;
    uint32_t blocks_one = live_blocks;
    CALL(ds_DuplicateSoundBuffer, 0, b, out);
    uint32_t d = MEM32(out);
    check("the duplicate shares the source's samples", alive(d) && buf_of(d)->mem == src_mem);
    check("and takes no sample memory of its own", live_bytes - base_bytes < 2 * 16000 && live_blocks > blocks_one);
    CALL(b_Release, b);
    check("releasing the source keeps the samples the duplicate plays", alive(d) && MEM32(src_mem + 100) == 0x12345678);
    check("the duplicate now owns them", !(buf_of(d)->flags & DUPLICATE));
    CALL(b_Release, d);
    check("releasing the duplicate frees everything", live_blocks == base_blocks && live_bytes == base_bytes);

    puts("a duplicate released first");
    b = make_buffer(16000, 0x10);
    CALL(ds_DuplicateSoundBuffer, 0, b, out);
    d = MEM32(out);
    CALL(b_Release, d);
    check("the source's samples stay", alive(b) && MEM32(buf_of(b)->mem) != 0xDDDDDDDDu);
    CALL(b_Release, b);
    check("then everything is freed", live_blocks == base_blocks && live_bytes == base_bytes);

    puts("the primary buffer");
    uint32_t p = make_buffer(0, 1), p_blocks = live_blocks;
    check("Release keeps it", CALL(b_Release, p) == 0 && alive(p));
    check("CreateSoundBuffer hands the same one out again", make_buffer(0, 1) == p && live_blocks == p_blocks);

    puts("many sounds played and released (a long session)");
    for (int i = 0; i < 2000; i++) {
        uint32_t s = make_buffer(4000, 0x10);
        CALL(ds_DuplicateSoundBuffer, 0, s, out);
        uint32_t s2 = MEM32(out), s3 = query(s2, 0x279AFA86u);
        CALL(b_Release, s), CALL(b_Release, s2), CALL(s3_Release, s3);
    }
    check("the guest heap holds what it held before", live_blocks == p_blocks && dsound_live() == 1);

    SDL_CloseAudioDevice(audio);
    SDL_DestroyMutex(mx);
    SDL_Quit();
    puts(failures ? "FAILED" : "PASS");
    return failures != 0;
}
