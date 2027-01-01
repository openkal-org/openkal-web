// The loader's part: an image that lies in the program's memory is started, and told of the end.
//
// The module that okbc wrote has placed the image and written its pointers. What a loader does
// beyond that is here: the initialisers, the entry, the finalisers, and the names of `oki.h'.
export module openkal.web:loader;
import std;
import :process;
import :types;

export namespace okweb::loader {

// What the image says of itself, read where it lies.
struct Headers {
    Size at = 0;
    unsigned count = 0;
    Size initialisers = 0;
    Size initialisers_size = 0;
    Size finalisers = 0;
    Size finalisers_size = 0;
    Size needs = 0;  // interfaces, as positions of `kal_interfaces'
};
std::optional<Headers> headers(Size base);

// Runs the image to its end, on the task that runs the program. Does not return.
[[noreturn]] void run(Size stack);
// The program ends as its loader ends it: whoever asked is told, the finalisers run, and it is
// over.
[[noreturn]] void exit(int status, Size stack);

void at_end(Guard& guard, Word ends);
int each(Word callback, Word context, Size stack);

}  // namespace okweb::loader
