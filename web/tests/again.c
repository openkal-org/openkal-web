/* Says what its data, its zeros and its stack hold as it begins, and leaves all three changed: a program that is started
 * again in the same instance and the same memory says the same. */
typedef unsigned long Size;
struct stream { Size handle; };
struct stream kal_stdout(void);
long kal_stream_write(struct stream to, const void* bytes, Size size);
static int data[4] = {3, 1, 4, 1};
static int zeros[20000];
static const char* const names[] = {"one ", "two ", "three "};
static const char* name = "first ";
static void say(const char* text) { Size size = 0; while (text[size]) ++size; kal_stream_write(kal_stdout(), text, size); }
static void number(Size value) {
    char text[24]; int at = 23; text[at] = 0;
    do text[--at] = (char)('0' + value % 10); while (value /= 10);
    say(text + at);
}
__attribute__((noinline)) static Size below(int fill) {
    volatile char deep[100000]; Size held = 0;
    for (Size at = 0; at < sizeof deep; at += 512) { if (!fill) held += deep[at] != 0; else deep[at] = 1; }
    return held;
}
int _start(void) {
    Size sum = 0;
    for (int at = 0; at < 20000; ++at) sum += (Size)(zeros[at] != 0), zeros[at] = at + 1;
    say(name), name = names[data[0] % 3];
    for (int at = 0; at < 4; ++at) number((Size)data[at]++);
    say(" "), number(sum), say(" "), number(below(0)), say("\n");
    return below(1) ? 1 : 7;
}
