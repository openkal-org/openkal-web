// openkal.secret: what the page keeps for its user. The kernel keeps nothing of it: an operation is
// asked of the page, and the task waits for the answer.
export module openkal.web:secrets;
import std;
import :process;
import :types;

export namespace okweb::secrets {

int open(Guard& guard, Word out);

// A name has two parts, in the program's memory.
struct Name {
    Word service;
    Word service_length;
    Word account;
    Word account_length;
};
int put(Guard& guard, Word store, const Name& name, Word secret, Word length);
Word get(Guard& guard, Word store, const Name& name, Word out, Word room);
int remove(Guard& guard, Word store, const Name& name);

// --- the page's side; with the lock held
// ----------------------------------------------------------

enum class Operation : std::uint8_t { get, put, remove };

// Whether the page keeps secrets. Where it does not, there is no store to open.
void set_there(bool there);
// What is asked: the operation, the two parts of the name behind the length of each, and what is to
// be kept. Empty where nobody waits for it any more.
std::string asked(unsigned number);
// A secret that was asked for is put in place of `bytes', and is no longer where it was.
void answer(unsigned number, int error, std::span<char> bytes);
void wipe(std::span<char> bytes);

}  // namespace okweb::secrets
