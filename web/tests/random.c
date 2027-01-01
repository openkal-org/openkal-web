/* Calls whatever the kernel has with whatever there is. What comes of a call is an error or nothing;
 * what it does to this program is the program's own affair. Arguments: where to begin, how many calls. */
typedef long long Word;
typedef unsigned int Size;
typedef unsigned long long Big;

#define X(name) \
    __attribute__((import_module("kal"), import_name(#name))) Word name(Word, Word, Word, Word, Word, Word, Word, Word, Word);
#include "names.h"
#undef X
static const struct {
    const char* name;
    Word (*call)(Word, Word, Word, Word, Word, Word, Word, Word, Word);
} calls[] = {
#define X(name) { #name, name },
#include "names.h"
#undef X
};

#define P(at) ((Word)(Size)(at))
#define COUNT(array) (sizeof(array) / sizeof *(array))

static Big state;
static Big next(void) {
    state ^= state << 13; state ^= state >> 7; state ^= state << 17;
    return state * 0x2545F4914F6CDD1DULL;
}

/* Far from what the program itself needs, which a call may write over otherwise. */
static Big (*buffers)[1 << 18];
enum { kBuffers = 8 };
static Word had[64]; /* what came of calls before: handles, addresses */
static unsigned hads;
static const char* const names[] = { "a", "b", "a/b", "/", "..", "bin/guest", "../a", ".", "", "a/../b", "c.sock", "/tmp/x" };

static Word function(Word a, Word b) { (void)b; return a; }

static void keep(Word value) {
    had[hads < COUNT(had) ? hads++ : next() % COUNT(had)] = value;
}

static Word any(void) {
    switch (next() % 16) {
        case 0: return 0;
        case 1: return (Word)(next() % 8);
        case 2: return (Word)1 << (next() % 64);
        case 3: return -1 - (Word)(next() % 4);
        case 4: return (Word)next();
        case 5: case 6: case 7: return P(&buffers[next() % kBuffers][next() % 4 ? 0 : next() % 512]);
        case 8: case 9: case 10: return hads ? had[next() % hads] : 0;
        case 11: return P(names[next() % COUNT(names)]);
        case 12: return (Word)(next() % 5000);
        case 13: return 4096 * (Word)(next() % 64);
        case 14: return P(&function);
        default: return (Word)(next() % 3);
    }
}

static int same(const char* a, const char* b) { while (*a && *a == *b) ++a, ++b; return *a == *b; }

static Big argument(Word which) {
    static char text[32];
    const Word size = kal_env_arg(which, P(text), sizeof text, 0, 0, 0, 0, 0, 0);
    Big value = 0;
    for (Word i = 0; i < size; ++i) value = value * 10 + (Big)(text[i] - '0');
    return value;
}

static Word program(Word a, Word b) {
    (void)a; (void)b;
    state = argument(1) * 0x9E3779B97F4A7C15ULL + 1;
    buffers = (Big(*)[1 << 18])(Size)kal_alloc(kBuffers * sizeof *buffers, 4096, 0, 0, 0, 0, 0, 0, 0);
    for (Big times = argument(2); times--;) {
        for (int i = 0; i < 4; ++i) {
            Big* const place = &buffers[next() % kBuffers][next() % 32];
            *place = (Big)any();
        }
        const Size which = (Size)(next() % COUNT(calls));
        const char* const name = calls[which].name;
        if (same(name, "kal_exit") || same(name, "kal_abort") || same(name, "kal_process_end_as_requested") ||
            same(name, "kal_time_sleep"))
            continue;
        Word given[9];
        const Big few = next() % 10;
        for (Big i = 0; i < COUNT(given); ++i) given[i] = i < few || next() % 2 ? any() : 0;
        /* A copy that began anywhere might begin another, and so on. */
        const int copies = same(name, "kal_space_start");
        if (copies || (same(name, "kal_task_start") && next() % 16)) given[0] = P(&function);
        if (copies && next() % 2) given[2] = P(buffers[4]);
        const Word came = calls[which].call(given[0], given[1], given[2], given[3], given[4], given[5], given[6], given[7], given[8]);
        if (came && next() % 4 == 0) keep(came);
        const Word written = (Word)buffers[next() % kBuffers][0];
        if (written > 0 && written < 100000 && next() % 4 == 0) keep(written);
    }
    return 7;
}

__attribute__((export_name("okbc.continue"))) void go_on(Word at) { (void)at; }
__attribute__((export_name("okbc.enter"))) Word enter(Word address, Word first, Word second, Word stack, Word thread) {
    (void)thread;
    Size at = (Size)stack, before;
    __asm__("global.get __stack_pointer\nlocal.set %0\nlocal.get %1\nglobal.set __stack_pointer" : "=r"(before) : "r"(at));
    Word result = ((Word(*)(Word, Word))(Size)address)(first, second);
    __asm__("local.get %0\nglobal.set __stack_pointer" :: "r"(before));
    return result;
}
__attribute__((export_name("entry"))) Word entry(void) { return P(&program); }
