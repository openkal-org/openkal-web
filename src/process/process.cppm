// Programs and their tasks, and how a task waits.
export module openkal.web:process;
import std;
import :object;
import :space;
import :sync;
import :types;

export namespace okweb {

struct Process;
class Queue;
class Directory;

// Directories in whose place a program finds others: those it was given at names beneath a
// directory it was given as well.
struct Covers {
    std::map<const Directory*, Ref<Object>> there;         // by what is covered, what is found
    std::map<const Directory*, const Directory*> beneath;  // and back
    bool empty() const {
        return there.empty();
    }
};

// What is told that a program ended by itself, after what it held was let go.
struct Ending : Object {
    virtual void program_ended() = 0;
};

// A worker that carries a task's calls on where the worker before had no more stack of its engine.
// It is one of the two that runs, and the other waits at the word.
struct Helper {
    enum State : std::uint32_t { absent, idle, asked, done, gone };
    std::uint32_t state = absent;
    unsigned slot = 0;  // what it holds the lock as
    Size call = 0;
};

struct Task : Object {
    unsigned slot = 0;
    // It outlasts the task: one may be begun as its program ends, and be told of that after.
    Ref<Process> process;
    Size identity = 0;

    // Where it begins, and its stack.
    Size entry = 0;
    Word argument = 0;
    Size stack = 0;
    Size stack_size = 0;
    bool is_program = false;    // it runs the program's entry, with what goes before and after
    bool ends_program = false;  // when it returns, so does the program

    // How long it ran: since when it is not waiting, and what it had before.
    Size runs_since = 0;
    Size ran = 0;

    // Waiting: the word turns 1 as it is woken. One that a queue has chosen stays in it until it
    // goes on: where it leaves instead, another one is chosen.
    std::uint32_t woken = 0;
    bool is_chosen = false;
    Queue* queue = nullptr;
    Task* next = nullptr;
    Task* before = nullptr;

    std::deque<Helper> helpers;
    bool ended = false;
};

enum class Waited { woken, late, leaving };

class Guard;

// Something that is told whenever a queue it watches is woken: a queue of operations, which then
// looks which of them can be carried out.
class Watcher {
public:
    virtual void stirred() = 0;
protected:
    ~Watcher() = default;
};

// Tasks that wait for one thing, the first that came first.
class Queue {
public:
    Queue() = default;
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;
    ~Queue();

    // Lets the lock go, waits until it is woken or the monotonic clock is at `until', and has the
    // lock again. With `kNow' it does not wait, and the lock is not let go.
    Waited wait(Guard& guard, Size until);
    unsigned wake(Size count);
    unsigned wake_all() {
        return wake(kForever);
    }
    bool empty() const {
        return first_ == nullptr;
    }

    void watch(Watcher& watcher);
    void leave(Watcher& watcher) {
        std::erase(watchers_, &watcher);
    }
    // The task waits no more, and will not do what it was chosen for.
    void leave(Task& task);
private:
    void remove(Task& task);
    Task* first_ = nullptr;
    Task* last_ = nullptr;
    std::vector<Watcher*> watchers_;
};

// Programs that end together: whoever starts one says which it belongs to, and what it starts
// belongs to the same.
struct Unit : Object {
    unsigned number = 0;
    Size memory_limit = 0;  // zero where there is none
};

struct Process : Object {
    unsigned number = 0;
    Size since = 0;  // when it was started, by the wall clock
    Ref<Unit> unit;
    // Who started it, where it is to end with that one.
    unsigned bound_to = 0;
    // Programs that were held to what they were given, from the outermost: this one is within them.
    std::vector<unsigned> enclosures;
    bool confined() const {
        return !enclosures.empty();
    }
    Handles handles;
    Space space;
    Backing backing;  // with the image

    std::vector<std::string> arguments;
    std::vector<std::pair<std::string, std::string>> variables;
    std::string image;
    std::string system = "web";
    bool off_network = false;  // it opens no endpoint at an address
    // The file it is started from, while that is read; and what came of it.
    Ref<Object> file;
    std::optional<int> begun;
    Queue begun_queue;
    // Where it begins in memory that is a copy of another program's.
    struct Within {
        Size entry;
        Word argument;
        Size stack;
    };
    std::optional<Within> within;

    struct Preopen {
        std::string name;  // what the program is told
        Word handle = 0;
        // What it is, for a program that released the handle and asks again.
        Ref<Object> directory;
    };
    std::vector<Preopen> preopens;
    Covers covers;
    Word streams[3] = {};
    std::multimap<Size, Ref<Object>> regions;  // files that are mapped, by where they are
    std::vector<Ref<Ending>> endings;

    // Words of the program that tasks wait at.
    std::map<Size, std::unique_ptr<Queue>> words;
    // Tasks the program started and has not waited for, by their identity.
    std::map<Size, Ref<Task>> started;
    Queue tasks_end;

    // The image, as the module placed it.
    Size base = 0;
    Size end = 0;
    Size entry = 0;
    std::vector<Size> ends;  // structures of images that asked to be told of the end

    unsigned tasks = 0;
    Size ran = 0;  // what its tasks that ended ran
    bool over = false;
    int status = 0;
    int terminated = kByItself;
    Queue over_queue;

    // The word that counts requests to end, once the program has asked for it; and the last cause.
    Size requests = 0;
    unsigned requested = 0;
    int cause = cause::asked;
};

// The task this worker runs, or null where it runs none; and how many of the task's workers had no
// more stack before this one. Both are said as a worker begins: what a worker has of its own lies
// in memory that was used before.
Task* running();
unsigned running_level();
void set_running(Task* task, unsigned level = 0);
// Helpers that wait for something to carry on are told that nothing comes.
void dismiss_helpers(Task& task);

// Whether this worker is in the midst of what is done under the lock.
bool is_locked_here();
// Whoever waits for the lock looks around once.
void nudge_lock();

// The lock, held for as long as this lives. As it ends in a program that is over, the task leaves.
class Guard {
public:
    Guard();
    ~Guard();
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;

    Task& task() const {
        return *running();
    }
    Process& process() const {
        return *running()->process;
    }
    // The program is over: what was asked is not carried further.
    bool leaving() const {
        return process().over;
    }

    void open();
    void close();
};

// What the page's own worker holds the lock as, and the store's; each is one worker, and the only
// one that does.
inline constexpr unsigned kPage = kTasks;
inline constexpr unsigned kStore = kTasks - 1;

// The lock, held by the page's worker, by the store's, or by a task's that is not in its program.
class Outside {
public:
    explicit Outside(unsigned who = kPage);
    // Does what is given while somebody else holds it (`Lock::acquire').
    Outside(unsigned who, const std::function<void()>& meanwhile);
    ~Outside();
    void open();
    void close();
    Outside(const Outside&) = delete;
    Outside& operator=(const Outside&) = delete;
private:
    unsigned who_;
};

Ref<Process> new_process();
Process* process_of(unsigned number);
// A task of the program, or null where there are as many as can be.
Task* new_task(Process& process);
Task* task_of(unsigned slot);
// Another worker for the same task, by a slot of its own; zero where there are as many as can be.
// `task_of' is the task for that slot too, whose own is another.
unsigned new_slot(Task& task);
void end_slot(unsigned slot);
// The task has nothing more to run.
void end_task(Task& task);
// The worker that has a slot is about to be taken away: whatever it holds is let go.
void retire_slot(unsigned slot);
// Nothing asks about the program any more.
void forget_process(unsigned number);
// The program is over: its tasks leave, and what it held is let go.
void end_process(Process& process, int status, int terminated);
// Asks it to end: a program that reads a word for it is told there, and any other is ended.
void request_end(Process& process, int cause);

// How long its tasks ran, all of them together. A page is not told the processor's time: this is
// the time they did not wait, in which a task that others were run in place of counts as well.
Size time_of(const Process& process);

Ref<Unit> new_unit();
void each_process(const std::function<void(Process&)>& done);
// Whether one program may ask about another: not from within what it is held to.
bool sees(const Process& process, const Process& other);
// What the unit's programs have of memory; and ends them all.
Size memory_of(const Unit& unit);
void end_unit(const Unit& unit, int status, int terminated);

Size deadline(Size nanoseconds);
// A deadline that has passed whenever it is asked about.
inline constexpr Size kNow = 0;

}  // namespace okweb
