// What this module asks of where it runs: a page's worker, or a program that tests it.
//
// A program lies in memory of its own, which this module does not see: every byte that goes to it
// or comes from it passes here. None of these is called with a pointer a program gave without its
// length.
export module openkal.web:host;
import std;
import :types;

export namespace okweb::host {

// Bytes of the calling program. False where they do not lie in its memory; nothing is then moved.
bool read(void* to, Size from, Size size);
bool write(Size to, const void* from, Size size);
bool clear(Size to, Size size);
// The word at an address of the program, read as other tasks write it.
bool load(Size address, std::uint32_t& value);

// The program's memory reaches this far, or it is made to. False where there is no more.
bool reach(Size end);

// Nanoseconds: of a clock that only goes forward, and since 1970.
Size monotonic();
Size wall();
Size granularity();
void random(void* to, Size size);
// How many tasks can run at one moment, and on how many cores; zero where that is not known.
unsigned parallelism();
unsigned cores();

// Calls the program's function at an address; what it returns. Not to be called with the lock held.
Word enter(Size address, Word first, Word second, Size stack);
// Calls what lies at an address of the program as okbc put it there, a call that another worker of
// the task had no more stack for; and has another worker do that (`page::carry_on').
void resume(Size call);
void deeper(unsigned slot, unsigned level);
// Leaves the program's code and this module's: the calling task has nothing more to run.
[[noreturn]] void leave();
// A task was made: something is to run it (`run_task').
void start(unsigned slot);

// Something was written to an outlet, and nothing had been left before it (`next_output'). Said
// with the lock held.
void output();
// A program is to be begun: its file is to be read, and it is begun or refused (`page').
void spawn(unsigned process);
// A program is to be begun in a copy of the calling one's memory: it is copied, and the program
// begun there (`page::begin_copy') or refused.
void copy(unsigned process);
// Somebody asked a program to end that reads a word of its own for it (`page::requested').
void request(unsigned process);
// Adds one to a word of a program that this worker does not run; only the page's worker can.
void count(unsigned process, Size address);
// A way out of the page has something to be done (`page::outside_…').
void outside(unsigned passage);
// Something is asked of the page about a secret (`page::secret_asked').
void secret(unsigned number);
// The program ended: by itself, or by what (`kByItself').
void ended(unsigned process, int status, int terminated);

// Bytes that outlast the page. One worker reads and writes them.
class Medium {
public:
    virtual ~Medium() = default;
    virtual Size size() = 0;
    // False where there is no room for a longer one.
    virtual bool resize(Size size) = 0;
    virtual bool read(Size at, std::span<std::byte> to) = 0;
    virtual bool write(Size at, std::span<const std::byte> from) = 0;
    // What was written before outlasts whatever happens after.
    virtual bool flush() = 0;
};
// The one there is where this runs.
Medium& medium();

}  // namespace okweb::host
