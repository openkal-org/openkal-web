// What the page asks of this module: files put where programs find them, programs begun and ended,
// terminals. Called by the page's one worker, except where a function says that a task's worker
// does.
export module openkal.web:page;
import std;
import :space;
import :types;

export namespace okweb::page {

struct Bytes {
    const void* at;
    std::size_t size;
    std::string_view text() const {
        return {static_cast<const char*>(at), size};
    }
};

// Files by a number, until they are closed. A new one is nowhere until it is named, and then in
// place of what had the name; `add_to_file' puts bytes behind those it has, as many as there are,
// for what was added before may leave memory. One that is there is opened by its name.
unsigned new_file(bool executable);
int add_to_file(unsigned file, Bytes bytes);
int name_file(unsigned file, Bytes path);
// The number, or the negated error; its length; and its bytes.
int open_file(Bytes path);
Size length_of(unsigned file);
Word read_file(unsigned file, Size offset, void* to, std::size_t size);
void close_file(unsigned file);

int put_link(Bytes path, Bytes target);
int put_directory(Bytes path);
// A name given to what another one leads to, in place of what had it; and one taken away.
int rename(Bytes from, Bytes to);
int remove(Bytes path);
// Its length, or the negated error.
Word file_size(Bytes path);

// Streams of the page: where output goes, what a program reads, and both with a screen's manners.
unsigned new_outlet();
unsigned new_inlet();
unsigned new_terminal(unsigned columns, unsigned rows);
// The next of what was written, and where to: see `next_output'. And so much of it was dealt with.
std::size_t output(void* to, std::size_t room, unsigned& outlet);
void taken(unsigned outlet, Size size);
void given(unsigned stream, Bytes bytes);
void resized(unsigned terminal, unsigned columns, unsigned rows);
void close(unsigned stream);

// The secrets of the page's user, where it keeps them (`secrets'): what is asked, whose length is
// returned, and the answer to it, which is wiped where it was.
void secrets(bool there);
std::size_t secret_asked(unsigned number, char* to, std::size_t room);
void secret_answer(unsigned number, int error, std::span<char> bytes);

// The network, for a page that has somebody to carry to it. A way out is asked about as it is said
// to have something (`host::outside'): what it is to, and whether it was opened yet; what goes out;
// what comes in.
void outside(bool there);
struct Way {
    enum class State : int { gone, opening, open, datagram, over } state;
    Address to;
};
Way way(unsigned passage);
void way_opened(unsigned passage, int error, const Address& local);
// Bytes to carry out; how many, or -1 where nothing comes any more.
int way_take(unsigned passage, void* to, std::size_t room);
// Bytes that came in: how many there was room for. The rest is to be given again.
std::size_t way_give(unsigned passage, Bytes bytes);
// Nothing more comes in; and the way is not needed any longer.
void way_finished(unsigned passage);
void way_end(unsigned passage);
// Whether the program receives nothing more.
bool way_unheard(unsigned passage);
// A letter out, with where it goes: its size, or -1 where there is none.
int way_letter(unsigned passage, void* to, std::size_t room, Address& address);
void way_came(unsigned passage, Bytes bytes, const Address& from);

unsigned new_program();
void argument(unsigned program, Bytes value);
void variable(unsigned program, Bytes name, Bytes value);
// The first is the directory the program is started in.
void directory(unsigned program, Bytes name, Bytes path);
void image(unsigned program, Bytes name);
// A file it is started from, after its arguments were given; `kOk', or why it cannot be.
int file(unsigned program, Bytes path);
void stream(unsigned program, unsigned which, unsigned outlet);
// Where its image lies and where its memory may end at most. The task that runs it, or zero.
unsigned begin(unsigned program, Size base, Size end, Size entry, Size limit);
// The same for a program whose memory is a copy of another one's, once it was copied.
unsigned begin_copy(unsigned program);
// Its memory holds something of another program there, before it is begun.
void unclean(unsigned program, Size from, Size to);
void end(unsigned program);
void forget(unsigned program);
// The first part of its memory at or behind `from' that may hold something; all else reads as zero.
Range written_memory(unsigned program, Size from);

// A program that another one starts (`host::spawn'): the file it is of, what tells that file as it
// is now from any other, and then `begin', or why it is not begun.
Size program_file_size(unsigned program);
Size program_file_identity(unsigned program);
Size program_file_changed(unsigned program);
Word read_program_file(unsigned program, Size offset, void* to, std::size_t size);
// The directory that the user's translated images are kept in, by the program's variables: the
// length of its name, of which as much is written as there is room for.
std::size_t translations(unsigned program, char* to, std::size_t room);
// What it was started as: its first argument.
std::size_t started_as(unsigned program, char* to, std::size_t room);
// Where the start was refused: the name that a file led to and that has the error, if one did.
std::size_t led_to(unsigned program, char* to, std::size_t room);
void refused(unsigned program, int error);
// It was asked to end (`host::request').
void requested(unsigned program);

// By the worker of the task: runs it to its end; and after it left.
void run(unsigned task);
void over(unsigned task);
// Its code did what it may not: `cause' says what.
void failed(unsigned task, int cause);
// Whether this worker left the kernel in the midst of a change: then nobody can go on.
bool is_broken();
// The task's worker is about to be ended from outside.
void retire(unsigned task);

}  // namespace okweb::page
