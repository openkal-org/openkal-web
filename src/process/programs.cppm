// openkal.process: programs that programs start, the units they belong to, and pipes between them.
export module openkal.web:programs;
import std;
import :object;
import :process;
import :types;
import :volume;

export namespace okweb {

// A program as another one holds it.
struct Held final : Object {
    enum class How { started, itself, found };
    Held(Ref<Process> of, How as) : process(std::move(of)), how(as) {}
    Ref<Process> process;
    How how;
};

// A unit as a program holds it; one that was found by its reference may only be observed.
struct HeldUnit final : Object {
    HeldUnit(Ref<Unit> of, bool controls) : unit(std::move(of)), controlled(controls) {}
    Ref<Unit> unit;
    bool controlled;
};

namespace programs {

// A file that can be started, and what is said to it besides what its starter says.
struct Program {
    int error = kOk;
    Ref<File> file;
    std::string path;  // of the program; with an error, the name that a file led to and that has it
    std::vector<std::string> before;  // in place of its first argument, where it is run by another
    std::vector<std::string> after;   // behind that
    struct Value {
        std::string name;
        std::string value;
        bool is_prepended;
    };
    std::vector<Value> values;
};
// What is found at a name, and the name itself, that is without what a link at its end leads to.
Program program_at(Volume::Found found, Volume::Found named);
// Says it to a program that has the arguments and variables its starter gave it.
void say(Program program, Process& process);

struct Start {
    Word how;
    Word path;
    Word path_length;
    Word arguments;
    Word argument_lengths;
    Word argument_count;
    Word variables;
    Word variable_lengths;
    Word variable_count;
    Word streams;
    Word out;
};

int spawn(Guard& guard, const Start& start);
// A program in a copy of the calling one's memory, which begins at a function of it.
int start_copy(Guard& guard, Word entry, Word argument, Word stack, Word out);
int pipe(Guard& guard, Word reads, Word writes);
int wait(Guard& guard, Word process, Word status, Word terminated, Size until);
int terminate(Guard& guard, Word process);
Word stop_requested(Guard& guard);
int end_as_requested(Guard& guard);
int itself(Guard& guard, Word out);
int open_id(Guard& guard, Size id, Word out);
int info(Guard& guard, Word process, std::uint32_t wanted, Word out);
Word name(Guard& guard, Word process, Word out, Word room);
int limits(Word grants);
// What `kal_env_resources' answers.
int preference(const Process& process);

int enter_unit(Guard& guard, Word unit);
int terminate_unit(Guard& guard, Word unit);
int foreground(Guard& guard, Word terminal, Word unit);
int create_unit(Guard& guard, Word out, Word reference, Word room, Word used);
int open_unit(Guard& guard, Word reference, Word length, Word out);
int observe_unit(Guard& guard, Word unit, Word reference, Word length, Word state);
int retire_unit(Guard& guard, Word unit, Word reference, Word length, Word continuation,
                Word state);
int use_of_unit(Guard& guard, Word unit, Word out);
int limit_unit(Guard& guard, Word unit, Size sort, Size value);
int members_of_unit(Guard& guard, Word unit, Word ids, Word room, Word count);
int reference_of_unit(Guard& guard, Word unit, Word reference, Word room, Word used);

}  // namespace programs

}  // namespace okweb
