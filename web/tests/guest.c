/* A program as a module of okbc has it (okbc, docs/spec/module.md), written by hand: what tests of the
 * runner run while they are about the runner. Its functions are entered through its table. */
typedef long long Word;
typedef unsigned int Size;

#define KAL(name) \
    __attribute__((import_module("kal"), import_name(#name))) Word name(Word, Word, Word, Word, Word, Word, Word, Word, Word)
KAL(kal_stdin); KAL(kal_stdout); KAL(kal_stream_write); KAL(kal_stream_read); KAL(kal_exit);
KAL(kal_env_arg); KAL(kal_env_arg_count); KAL(kal_fs_preopen); KAL(kal_fs_open); KAL(kal_stream_of);
KAL(kal_close); KAL(kal_task_start); KAL(kal_task_join); KAL(kal_task_wait); KAL(kal_task_wake);
KAL(kal_alloc); KAL(kal_memory_info); KAL(kal_abort); KAL(kal_time_sleep); KAL(kal_terminal_props); KAL(kal_time_monotonic);
KAL(kal_process_spawn); KAL(kal_process_wait); KAL(kal_process_pipe); KAL(kal_process_terminate);
KAL(kal_process_stop_requested); KAL(kal_process_end_as_requested); KAL(kal_process_job_terminate);
KAL(kal_process_job_limit); KAL(kal_fs_open_dir); KAL(kal_fs_info); KAL(kal_env_image);
KAL(kal_env_var); KAL(kal_conn_open); KAL(kal_conn_shutdown); KAL(kal_datagram_open); KAL(kal_datagram_send_to);
KAL(kal_space_start); KAL(kal_secret_open); KAL(kal_secret_put); KAL(kal_secret_get); KAL(kal_secret_remove);
KAL(kal_datagram_recv_from); KAL(kal_fs_read_at); KAL(kal_fs_write_at); KAL(kal_fs_rename);

#define P(at) ((Word)(Size)(at))
#define CALL0(f) f(0, 0, 0, 0, 0, 0, 0, 0, 0)
#define CALL1(f, a) f(a, 0, 0, 0, 0, 0, 0, 0, 0)
#define CALL2(f, a, b) f(a, b, 0, 0, 0, 0, 0, 0, 0)
#define CALL3(f, a, b, c) f(a, b, c, 0, 0, 0, 0, 0, 0)
#define CALL5(f, a, b, c, d, e) f(a, b, c, d, e, 0, 0, 0, 0)

static Size length(const char* text) { Size n = 0; while (text[n]) ++n; return n; }
static void say(const char* text) { CALL3(kal_stream_write, CALL0(kal_stdout), P(text), length(text)); }
static void number(Word value) {
    if (value < 0) { say("-"); value = -value; }
    char text[24]; int at = 23; text[at] = 0;
    do { text[--at] = (char)('0' + value % 10); value /= 10; } while (value);
    say(text + at);
}
static int same(const char* a, const char* b) { while (*a && *a == *b) ++a, ++b; return *a == *b; }

/* Starts /bin/guest, or what is named, with one argument; what of its start is not said is zero. */
struct how { Word base, work, job, grants, grant_count, flags; };
struct grant { Word directory, name, length; };
static Word start(const char* name, const char* what, struct how how, Word* streams, Word* out) {
    Word root = 0, size = 0; static char text[128];
    if (CALL5(kal_fs_preopen, 1, P(&root), P(text), 128, P(&size))) return -1;
    how.base = root; if (!how.work) how.work = root;
    Word args[2] = { P(name), P(what) }, lens[2] = { length(name), length(what) };
    Word rest[3] = { 0, P(streams), P(out) };
    return kal_process_spawn(P(&how), P(name + 1), length(name + 1), P(args), P(lens), 2, 0, 0, P(rest));
}
static Word ended(Word process, int* by) {
    int status = -1; CALL3(kal_process_wait, process, P(&status), P(by)); return status;
}

/* What is at 192.0.2.1 and the port of the variable PORT; tests/carrier.ts stands there. */
struct endpoint { unsigned char address[24]; unsigned length, port; };
static struct endpoint peer(void) {
    static char text[16]; Word size = CALL5(kal_env_var, P("PORT"), 4, P(text), 16, 0);
    struct endpoint there = { { 192, 0, 2, 1 }, 4, 0 };
    for (Word i = 0; i < size; ++i) there.port = there.port * 10 + (unsigned)(text[i] - '0');
    return there;
}

enum { much = 8 << 20, piece = 64 << 10 };
static char sent[piece];
static Word sends(Word conn, Word unused) {
    (void)unused;
    Word stream = CALL2(kal_stream_of, 4, conn);
    for (Word done = 0; done < much; done += piece) {
        for (int i = 0; i < piece; ++i) sent[i] = (char)((done + i) * 7 >> 3);
        if (CALL3(kal_stream_write, stream, P(sent), piece) != piece) return 1;
    }
    return CALL2(kal_conn_shutdown, conn, 2);
}

/* In a copy of the program's memory: it says what it found there by a handle it holds too, and returns. */
static int marker = 1;
static Word copied(Word writes, Word unused) {
    (void)unused;
    CALL3(kal_stream_write, writes, P(marker == 5 ? "five" : "none"), 4);
    marker = 6;
    CALL2(kal_close, 10, writes);
    return 9;
}

/* A copy that waits until it is asked to end, as the program it was made of does. */
static Word word_of_requests;
static Word waits(Word unused, Word other) {
    (void)unused; (void)other;
    unsigned* word = (unsigned*)(Size)word_of_requests;
    for (Word tries = 0; !__atomic_load_n(word, __ATOMIC_SEQ_CST); ++tries) {
        if (tries == 100) CALL1(kal_exit, 1);
        CALL1(kal_time_sleep, 20000000);
    }
    return CALL1(kal_exit, 4);
}

static unsigned turn;
static unsigned long long counted;

static Word count(Word times, Word unused) {
    (void)unused;
    for (Word i = 0; i < times; ++i) __atomic_fetch_add(&counted, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&turn, 1, __ATOMIC_SEQ_CST);
    CALL3(kal_task_wake, P(&turn), 8, 0);
    return 0;
}
/* Computes on without a call and without an end, with the check that okbc puts at the head of a loop (M-21). */
static Word computes(Word a, Word b) {
    (void)a; (void)b;
    for (;;) {
        if (*(volatile unsigned*)124) __builtin_trap();
        __atomic_fetch_add(&counted, 1, __ATOMIC_SEQ_CST);
    }
}

/* Whether the program's main thread runs here, as the runner says it (M-29). */
__asm__(".globaltype okbc_main, i32\n.import_module okbc_main, okbc\n.import_name okbc_main, main\n");
static Word is_main(Word to, Word unused) {
    int is;
    (void)unused;
    __asm__("global.get okbc_main\nlocal.set %0" : "=r"(is));
    if (to) *(Word*)(Size)to = is;
    return is;
}

/* A call that is made elsewhere: what is called with, and what came of it. */
__attribute__((import_module("okbc"), import_name("deeper"))) void deeper(Word);
static int says;
static Word down(Word n) {
    if (n == -1000) CALL1(kal_exit, 6);
    if (n == -150) __builtin_trap();
    if (!n) return 0;
    if (says && n % 10 == 0) { number(n); say(" "); }
    if (n % 100) return down(n - 1) + 1;
    struct { Word n, result; } call = { n - 1, 0 };
    deeper(P(&call));
    return ((volatile Word*)&call)[1] + 1;
}
__attribute__((export_name("okbc.continue"))) void go_on(Word at) {
    Size before;
    __asm__("global.get __stack_pointer\nlocal.set %0\nlocal.get %1\nglobal.set __stack_pointer" : "=r"(before) : "r"((Size)at - 64));
    ((Word*)(Size)at)[1] = down(((Word*)(Size)at)[0]);
    __asm__("local.get %0\nglobal.set __stack_pointer" :: "r"(before));
}

/* In place of okbc where it is asked for code that a program wrote (FILE --written-at AT [--entry ENTRY] -o OUT ...): what okbc made of
 * the same bytes before is /code/ENTRY-SUM.wasm, and /code/none.wasm that of no entry. Of what it lacks it puts the bytes in /lacks,
 * by AT-ENTRY-SUM, for code.ts to have it made. */
static Size put(char* to, Size at, const char* text) { while (*text) to[at++] = *text++; to[at] = 0; return at; }
static Word copies(Word root, const char* from_name, const char* to_name, unsigned* sum) {
    static char bytes[4096]; Word from = 0, to = 0;
    if (CALL5(kal_fs_open, root, P(from_name + 1), length(from_name + 1), 1, P(&from))) return 1;
    if (to_name && CALL5(kal_fs_open, root, P(to_name + 1), length(to_name + 1), 6, P(&to))) return 2;
    for (Word some; (some = CALL3(kal_stream_read, CALL2(kal_stream_of, 3, from), P(bytes), 4096)) > 0;) {
        for (Word i = 0; sum && i < some; ++i) *sum = (*sum ^ (unsigned char)bytes[i]) * 16777619u;
        if (to_name) CALL3(kal_stream_write, CALL2(kal_stream_of, 3, to), P(bytes), some);
    }
    return 0;
}
static Word writes_code(const char* of) {
    static char made[96], lacks[128], at[32], given[64], text[64]; Word root = 0, size = 0;
    CALL5(kal_fs_preopen, 0, P(&root), P(text), 64, P(&size));
    at[CALL3(kal_env_arg, 3, P(at), 31)] = 0;
    unsigned sum = 2166136261u;
    if (copies(root, of, 0, &sum)) return 1;
    int k = 23; static char digits[24];
    do digits[--k] = (char)('0' + sum % 10), sum /= 10; while (sum);
    Size n = put(made, 0, "/code/none"), m = put(lacks, put(lacks, put(lacks, 0, "/lacks/"), at), "-");
    given[CALL3(kal_env_arg, 4, P(given), 63)] = 0;
    const int has_entry = same(given, "--entry");
    if (has_entry) {
        given[CALL3(kal_env_arg, 5, P(given), 63)] = 0;
        n = put(made, put(made, put(made, put(made, 0, "/code/"), given), "-"), digits + k);
        m = put(lacks, m, given);
    }
    put(made, n, ".wasm"), put(lacks, put(lacks, m, "-"), digits + k);
    given[CALL3(kal_env_arg, has_entry ? 7 : 5, P(given), 63)] = 0;
    const Word failed = copies(root, made, given, 0);
    if (failed == 1) { copies(root, of, lacks, 0); say("nothing was made before of "); say(made); }
    return failed;
}

static Word program(Word a, Word b) {
    (void)a; (void)b;
    static char what[128];
    Word size = CALL3(kal_env_arg, 1, P(what), 127);
    what[size > 0 ? size : 0] = 0;
    static char how[16];
    CALL3(kal_env_arg, 2, P(how), 15);
    if (same(how, "--written-at")) return writes_code(what);
    if (what[0] == '/') {         /* in place of okbc: the module it writes is this program's own */
        static char to[128], bytes[4096]; Word root = 0, from = 0, out = 0, n = CALL3(kal_env_arg, 3, P(to), 127);
        Word image = 0; CALL5(kal_fs_preopen, 0, P(&root), P(bytes), 64, P(&image));
        if (CALL5(kal_fs_open, root, P(what + 1), length(what + 1), 1, P(&image))) return 1;
        CALL3(kal_stream_read, CALL2(kal_stream_of, 3, image), P(bytes), 4096);
        say("\rokbc: 40%");
        if (bytes[17] == 'n') { say("\r          \rthis one is not to be translated"); return 3; }
        if (bytes[17] == 's') CALL1(kal_time_sleep, 1500000000);
        if (CALL5(kal_fs_open, root, P("bin/okbc"), 8, 1, P(&from)) || CALL5(kal_fs_open, root, P(to + 1), n - 1, 6, P(&out))) return 2;
        while ((n = CALL3(kal_stream_read, CALL2(kal_stream_of, 3, from), P(bytes), 4096)) > 0) CALL3(kal_stream_write, CALL2(kal_stream_of, 3, out), P(bytes), n);
        return 0;
    }
    if (same(what, "hello")) { say("hello from "); size = CALL3(kal_env_arg, 0, P(what), 63); what[size] = 0; say(what); say("\n"); return 7; }
    if (same(what, "file")) {
        Word directory = 0, file = 0; Word n = 0; static char text[128];
        CALL5(kal_fs_preopen, 0, P(&directory), P(text), 128, P(&n));
        if (CALL5(kal_fs_open, directory, P("in.txt"), 6, 1, P(&file))) return 1;
        n = CALL3(kal_stream_read, CALL2(kal_stream_of, 3, file), P(text), 128);
        CALL2(kal_close, 3, file);
        if (CALL5(kal_fs_open, directory, P("out.txt"), 7, 2 | 4 | 16, P(&file))) return 2;
        for (Word i = 0; i < n; ++i) if (text[i] >= 'a' && text[i] <= 'z') text[i] -= 32;
        return CALL3(kal_stream_write, CALL2(kal_stream_of, 3, file), P(text), n) == n ? 0 : 3;
    }
    if (same(what, "tasks")) {
        Word tasks[8];
        for (int i = 0; i < 8; ++i) if (CALL3(kal_task_start, P(&count), 20000, P(&tasks[i]))) return 1;
        for (int i = 0; i < 8; ++i) CALL1(kal_task_join, tasks[i]);
        number((Word)counted); say("\n");
        return 0;
    }
    if (same(what, "wait")) {
        Word task;
        CALL3(kal_task_start, P(&count), 1000, P(&task));
        while (!__atomic_load_n(&turn, __ATOMIC_SEQ_CST)) CALL3(kal_task_wait, P(&turn), 0, 0);
        number((Word)counted);
        /* A word that is no longer what it was taken for ends the wait; a timeout is told apart from that. */
        say(" "); number(CALL3(kal_task_wait, P(&turn), 0, 0));
        say(" "); number(CALL3(kal_task_wait, P(&turn), turn, 1000)); say("\n");
        return 0;
    }
    if (same(what, "exit")) {     /* it ends while another task never asks the kernel anything */
        Word task;
        CALL3(kal_task_start, P(&computes), 0, P(&task));
        CALL1(kal_exit, 5);
    }
    if (same(what, "echo")) {
        static char text[256];
        for (;;) {
            Word n = CALL3(kal_stream_read, CALL0(kal_stdin), P(text), 256);
            if (n <= 0) return 0;
            say("> "); CALL3(kal_stream_write, CALL0(kal_stdout), P(text), n);
        }
    }
    if (same(what, "trap")) __builtin_trap();
    if (same(what, "much")) {
        Word size = 1 << 20; Word at = CALL2(kal_alloc, size, 16);
        for (Size i = 0; i < size; ++i) ((char*)(Size)at)[i] = 'x';
        for (int i = 0; i < 16; ++i) if (CALL3(kal_stream_write, CALL0(kal_stdout), at, size) != size) return 1;
        return 0;
    }
    if (same(what, "counts")) {   /* lines that can be told apart */
        for (int i = 0; i < 100000; ++i) { number(i); say(" of 100000\n"); }
        return 0;
    }
    if (same(what, "starts")) {   /* another one's output through a pipe, and its status */
        Word mine, theirs, process; int by; static char text[64];
        if (CALL2(kal_process_pipe, P(&mine), P(&theirs))) return 1;
        Word streams[3] = { 0, theirs, 0 };
        Word error = start("/bin/guest", "hello", (struct how){0}, streams, &process);
        if (error) return 100 + error;
        CALL2(kal_close, 10, theirs);
        say("it says: ");
        for (Word n; (n = CALL3(kal_stream_read, mine, P(text), 64)) > 0;) CALL3(kal_stream_write, CALL0(kal_stdout), P(text), n);
        Word status = ended(process, &by); number(status); say(" "); number(by); say("\n");
        return 0;
    }
    if (same(what, "script")) {
        Word process; int by;
        Word error = start("/bin/hello", "ignored", (struct how){0}, 0, &process);
        if (error) return 100 + error;
        return ended(process, &by);
    }
    if (same(what, "refusals")) {
        Word process;
        number(start("/bin/none", "", (struct how){0}, 0, &process)); say(" ");
        number(start("/bin/text", "", (struct how){0}, 0, &process)); say(" ");
        number(start("/bin", "", (struct how){0}, 0, &process)); say(" ");
        number(start("/bin/garbage", "", (struct how){0}, 0, &process)); say("\n");
        return 0;
    }
    if (same(what, "unit")) {     /* two programs of one unit, ended together */
        Word unit = 0, first, second; int by;
        if (start("/bin/guest", "wait-for-ever", (struct how){ .job = P(&unit) }, 0, &first)) return 1;
        if (start("/bin/guest", "spin", (struct how){ .job = P(&unit) }, 0, &second)) return 2;
        CALL1(kal_process_job_terminate, unit);
        number(ended(first, &by)); say(" "); number(by); say(" ");
        number(ended(second, &by)); say(" "); number(by); say("\n");
        return 0;
    }
    if (same(what, "limit")) {
        Word unit = 0, process; int by;
        if (start("/bin/guest", "grow", (struct how){ .job = P(&unit) }, 0, &process)) return 1;
        CALL3(kal_process_job_limit, unit, 1, 64 << 20);
        number(ended(process, &by)); say(" "); number(by); say("\n");
        return 0;
    }
    if (same(what, "grow")) for (;;) CALL2(kal_alloc, 1 << 20, 16);
    if (same(what, "spin")) computes(0, 0);
    if (same(what, "wait-for-ever")) for (;;) CALL1(kal_time_sleep, 1000000000000);
    if (same(what, "asked")) {    /* it is told of a request to end, and ends in that manner */
        Word word = CALL0(kal_process_stop_requested);
        say("ready\n");
        while (!__atomic_load_n((unsigned*)(Size)word, __ATOMIC_SEQ_CST)) CALL3(kal_task_wait, word, 0, 0);
        say("asked\n");
        CALL0(kal_process_end_as_requested);
    }
    if (same(what, "hears")) {    /* the same while it computes, by the word that okbc looks at in a loop (M-29) */
        Word word = CALL0(kal_process_stop_requested), task, other = 2;
        CALL3(kal_task_start, P(&is_main), P(&other), P(&task)); CALL1(kal_task_join, task);
        number(is_main(0, 0)); say(" "); number(other); say("\n");
        while (!__atomic_exchange_n((unsigned*)120, 0, __ATOMIC_SEQ_CST)) {}
        say("heard "); number(__atomic_load_n((unsigned*)(Size)word, __ATOMIC_SEQ_CST)); say("\n");
        return 3;
    }
    if (same(what, "confine")) {  /* held to one directory, whatever a link in it says */
        Word root = 0, size, given = 0, process; int by; static char text[64];
        CALL5(kal_fs_preopen, 1, P(&root), P(text), 64, P(&size));
        if (CALL5(kal_fs_open_dir, root, P("given"), 5, P(&given), 0)) return 1;
        struct grant grant = { given, P("/given"), 6 };
        if (start("/bin/guest", "confined", (struct how){ .work = given, .grants = P(&grant), .grant_count = 1, .flags = 32 }, 0, &process)) return 2;
        return ended(process, &by);
    }
    if (same(what, "confined")) {
        Word directory = 0, other = 0, file = 0, size; static char text[64];
        CALL5(kal_fs_preopen, 0, P(&directory), P(text), 64, P(&size));
        text[size] = 0; say(text); say(" ");
        number(CALL5(kal_fs_preopen, 1, P(&other), P(text), 64, P(&size))); say(" ");
        number(CALL5(kal_fs_open, directory, P("own.txt"), 7, 1, P(&file))); say(" ");
        number(CALL5(kal_fs_open, directory, P("leads/secret.txt"), 16, 1, P(&file))); say("\n");
        return 0;
    }
    if (same(what, "memory")) {   /* how much there is, in pieces of 16 MiB */
        int pieces = 0;
        while (CALL2(kal_alloc, 16 << 20, 16)) ++pieces;
        number(pieces * 16); say("\n");
        return 0;
    }
    if (same(what, "share")) {    /* how much there is for all programs, and what none has, in MiB */
        struct { Size size, present; Word total, available; } all = { .size = 24 };
        number(CALL1(kal_memory_info, P(&all))); say(" "); number(all.present); say(" ");
        number(all.total >> 20); say(" "); number(all.available >> 20); say("\n");
        return 0;
    }
    if (same(what, "copy")) {     /* what the copy says, how it ends, and what is left here as it was */
        static char stack[16384] __attribute__((aligned(16))); static char text[8];
        Word reads, writes, process; int status = 5, by = 5;
        marker = 5;
        if (CALL2(kal_process_pipe, P(&reads), P(&writes))) return 1;
        number(kal_space_start(P(&copied), writes, P(stack + sizeof stack), P(&process), 0, 0, 0, 0, 0));
        CALL2(kal_close, 10, writes);
        say(" "); number(CALL3(kal_stream_read, reads, P(text), 8)); say(text);
        say(" "); number(CALL3(kal_stream_read, reads, P(text), 8));
        say(" "); number(CALL3(kal_process_wait, process, P(&status), P(&by)));
        say(" "); number(status); number(by); number(marker); say("\n");
        return 0;
    }
    if (same(what, "starts-slowly")) { /* another one, which is asked to end before it began; this one is told of it */
        Word process; int by = 9;
        word_of_requests = CALL0(kal_process_stop_requested);
        say("starting\n");
        Word error = start("/bin/large", "hello", (struct how){0}, 0, &process);
        number(error); say(" "); number(error ? 0 : ended(process, &by)); say(" "); number(by);
        CALL3(kal_task_wait, word_of_requests, 0, 2000000000);  /* one is over before the other is told, or after */
        say(" "); number(__atomic_load_n((unsigned*)(Size)word_of_requests, __ATOMIC_SEQ_CST)); say("\n");
        return 5;
    }
    if (same(what, "copies")) {   /* itself, with much to copy, as it is asked to end: the copy hears of it too */
        static char stack[16384] __attribute__((aligned(16)));
        Word process; int by = 9; const Size much_more = 48 << 20;
        word_of_requests = CALL0(kal_process_stop_requested);
        char* all = (char*)(Size)CALL2(kal_alloc, much_more, 16);
        for (Size at = 0; at < much_more; at += 4096) all[at] = 1;
        say("copying\n");
        CALL1(kal_time_sleep, 15000000);
        Word error = kal_space_start(P(&waits), 0, P(stack + sizeof stack), P(&process), 0, 0, 0, 0, 0);
        number(error); say(" "); number(error ? 0 : ended(process, &by)); say("\n");
        return 5;
    }
    if (same(what, "secret")) {   /* what each operation says; the last is there for the next that asks */
        Word store = 0; static char text[8];
        Word error = CALL1(kal_secret_open, P(&store));
        number(error);
        if (!error) {
            say(" "); number(kal_secret_get(store, P("app"), 3, P("last"), 4, P(text), 8, 0, 0)); say(text);
            say(" "); number(kal_secret_put(store, P("app"), 3, P("key"), 3, P("hush"), 4, 0, 0));
            text[2] = 0;
            say(" "); number(kal_secret_get(store, P("app"), 3, P("key"), 3, P(text), 2, 0, 0)); say(text);
            say(" "); number(kal_secret_remove(store, P("app"), 3, P("key"), 3, 0, 0, 0, 0));
            say(" "); number(kal_secret_remove(store, P("app"), 3, P("key"), 3, 0, 0, 0, 0));
            say(" "); number(kal_secret_put(store, P("app"), 3, P("a\nb"), 3, P("hush"), 4, 0, 0));
            say(" "); number(kal_secret_put(store, P("app"), 3, P("last"), 4, P("kept"), 4, 0, 0));
        }
        say("\n");
        return 0;
    }
    if (same(what, "outside")) {  /* the error, how much came back, and how much of it is wrong */
        struct endpoint there = peer(); Word conn = 0, task, came = 0, wrong = 0;
        Word place[5] = { 40, 0, 0, 0, P(&there) };
        Word error = CALL3(kal_conn_open, 0, P(place), P(&conn));
        static char text[4096];
        if (!error) {
            Word stream = CALL2(kal_stream_of, 4, conn);
            if (CALL3(kal_task_start, P(&sends), conn, P(&task))) return 1;
            for (Word n; (n = CALL3(kal_stream_read, stream, P(text), 4096)) > 0; came += n)
                for (Word i = 0; i < n; ++i) wrong += text[i] != (char)((came + i) * 7 >> 3);
            CALL1(kal_task_join, task);
            CALL2(kal_close, 4, conn);
        }
        number(error); say(" "); number(came); say(" "); number(wrong); say("\n");
        return 0;
    }
    if (same(what, "variable")) {  /* what one of its variables holds */
        static char name[64], text[256];
        Word size = CALL5(kal_env_var, P(name), CALL3(kal_env_arg, 2, P(name), 64), P(text), 256, 0);
        CALL3(kal_stream_write, CALL0(kal_stdout), P(text), size);
        return 0;
    }
    if (same(what, "fetches")) {  /* a file of a site, as any program does: it asks for the name, connects and reads */
        static char host[64]; Size at = 0; host[CALL3(kal_env_arg, 2, P(host), 63)] = 0;
        static unsigned char asked[512] = { 7, 7, 1, 0, 0, 1 }, said[512];
        Size end = 12;
        for (Size from = 0; ; at = from = at + 1) {
            while (host[at] && host[at] != '.') ++at;
            asked[end++] = (unsigned char)(at - from);
            while (from < at) asked[end++] = (unsigned char)host[from++];
            if (!host[at]) break;
        }
        end += 2, asked[end++] = 1, ++end, asked[end++] = 1;
        struct endpoint server = { { 198, 18, 0, 1 }, 4, 53 }, from; Word letters, conn = 0;
        if (CALL2(kal_datagram_open, 0, P(&letters))) return 1;
        CALL5(kal_datagram_send_to, letters, P(asked), end, P(&server), 0);
        Word size = CALL5(kal_datagram_recv_from, letters, P(said), 512, P(&from), 0);
        number(said[3] & 15); say(" "); number(said[7]); say(" ");
        if (!said[7]) { say("no address\n"); return 2; }
        struct endpoint there = { { said[size - 4], said[size - 3], said[size - 2], said[size - 1] }, 4, 80 };
        number(there.address[0]); say("."); number(there.address[1]); say("\n");
        Word place[5] = { 40, 0, 0, 0, P(&there) };
        Word error = CALL3(kal_conn_open, 0, P(place), P(&conn));
        if (error) { number(error); say("\n"); return 3; }
        Word stream = CALL2(kal_stream_of, 4, conn); static char text[4096];
        const char* const parts[] = { "GET /letters.txt HTTP/1.0\r\nHost: ", host, "\r\nX-Of: guest\r\n\r\n" };
        for (int part = 0; part < 3; ++part) CALL3(kal_stream_write, stream, P(parts[part]), length(parts[part]));
        for (Word n; (n = CALL3(kal_stream_read, stream, P(text), 4096)) > 0;) CALL3(kal_stream_write, CALL0(kal_stdout), P(text), n);
        return 0;
    }
    if (same(what, "large") || same(what, "large-again")) {  /* pieces of a file, written and read in another order */
        static char text[4]; int writes = what[5] == 0, mib = 0, wrong = 0; Word directory = 0, file = 0, size;
        CALL5(kal_fs_preopen, 1, P(&directory), P(text), 4, P(&size));
        if (CALL5(kal_fs_open, directory, P("large"), 5, 1 | (writes ? 2 | 4 : 0), P(&file))) return 1;
        Word at = CALL2(kal_alloc, 1 << 20, 16); unsigned* words = (unsigned*)(Size)at;
        for (int i = 0; i < 96 && writes; ++i) {
            int which = i * 37 % 96;
            for (int j = 0; j < 1 << 18; ++j) words[j] = (unsigned)(which * 31 + j);
            if (CALL5(kal_fs_write_at, file, at, 1 << 20, (Word)which << 20, 0) != 1 << 20) return 2;
        }
        for (int i = 0; i < 96; ++i, ++mib) {
            int which = i * 59 % 96;
            if (CALL5(kal_fs_read_at, file, at, 1 << 20, (Word)which << 20, 0) != 1 << 20) return 3;
            for (int j = 0; j < 1 << 18; ++j) wrong += words[j] != (unsigned)(which * 31 + j);
        }
        number(mib); say(" "); number(wrong); say("\n");
        return 0;
    }
    if (same(what, "churn") || same(what, "churned")) {  /* files put in place by renaming, without an end */
        static char text[4]; static unsigned words[40000]; char name[3] = "f0"; Word directory = 0, file = 0, size;
        int writes = what[5] == 0, there = 0, wrong = 0;
        CALL5(kal_fs_preopen, 1, P(&directory), P(text), 4, P(&size));
        for (unsigned i = 1; writes; ++i) {
            for (int j = 0; j < 40000; ++j) words[j] = i;
            if (CALL5(kal_fs_open, directory, P("next"), 4, 2 | 4 | 16, P(&file))) return 1;
            if (CALL3(kal_stream_write, CALL2(kal_stream_of, 3, file), P(words), sizeof words) != sizeof words) return 2;
            CALL2(kal_close, 3, file);
            name[1] = (char)('0' + i % 8);
            if (kal_fs_rename(directory, P("next"), 4, directory, P(name), 2, 0, 0, 0)) return 3;
        }
        for (int i = 0; i < 8; ++i) {
            name[1] = (char)('0' + i);
            if (CALL5(kal_fs_open, directory, P(name), 2, 1, P(&file))) continue;
            ++there;
            if (CALL3(kal_stream_read, CALL2(kal_stream_of, 3, file), P(words), sizeof words) != sizeof words) ++wrong;
            for (int j = 0; j < 40000; ++j) wrong += words[j] != words[0] || words[0] % 8 != (unsigned)i;
        }
        number(there); say(" "); number(wrong); say("\n");
        return 0;
    }
    if (same(what, "letter")) {
        struct endpoint there = peer(), from; Word endpoint = 0; static char text[64];
        number(CALL2(kal_datagram_open, 0, P(&endpoint))); say(" ");
        CALL5(kal_datagram_send_to, endpoint, P("letter"), 6, P(&there), 0);
        number(CALL5(kal_datagram_recv_from, endpoint, P(text), 63, P(&from), 0)); say(" "); say(text); say("\n");
        return from.port != there.port;
    }
    if (same(what, "deep")) {     /* a recursion that is carried on by another worker every 100 calls */
        number(down(3000)); say(" ");
        number(down(250)); say("\n");
        return 0;
    }
    if (same(what, "deep-says")) { says = 1; down(500); return 0; }
    if (same(what, "deep-end")) { down(-850); return 1; }
    if (same(what, "deep-trap")) { down(-50); return 1; }
    if (same(what, "calls")) {    /* what one call costs */
        Word before = CALL0(kal_time_monotonic);
        for (int i = 0; i < 1000000; ++i) CALL0(kal_stdout);
        number((CALL0(kal_time_monotonic) - before) / 1000000); say(" ns\n");
        return 0;
    }
    return 64;
}

__attribute__((export_name("okbc.enter"))) Word enter(Word address, Word first, Word second, Word stack, Word thread) {
    (void)thread;
    Size at = (Size)stack, before;
    __asm__("global.get __stack_pointer\nlocal.set %0\nlocal.get %1\nglobal.set __stack_pointer" : "=r"(before) : "r"(at));
    Word result = ((Word(*)(Word, Word))(Size)address)(first, second);
    __asm__("local.get %0\nglobal.set __stack_pointer" :: "r"(before));
    return result;
}
__attribute__((export_name("entry"))) Word entry(void) { return P(&program); }
