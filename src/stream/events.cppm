// openkal.event: one task waits for many sources. The operations submitted upon a queue are carried
// out by the task that waits at it: it has the program's memory, and nobody watches between two
// waits.
export module openkal.web:events;
import std;
import :connections;
import :object;
import :process;
import :programs;
import :stream;
import :types;

export namespace okweb {

class Events final : public Object, public Watcher {
public:
    ~Events() override;
    void stirred() override;

    enum class Sort { read, write, receive, send, accept, exit, watch };
    struct Operation {
        Sort sort;
        Size tag = 0;
        // What it is upon, and by which handle, so that releasing that one cancels it.
        Ref<Object> object;
        Word number = 0;
        Word buffer = 0;
        Size size = 0;
        Size done = 0;
        Size seen = 0;
        std::optional<Queue*> source;
        // Being carried out, for which the lock may be let go; it is there until that is over.
        bool is_carried = false;
        bool is_cancelled = false;
    };
    int submit(Operation operation);
    void post(Size tag);
    int cancel(Size tag);
    // The handle is released: what was submitted upon it is cancelled.
    void released(Word number);
    Word wait(Guard& guard, Word out, Size count, Size until);
private:
    bool carry_out(Guard& guard, Operation& operation);
    void complete(const Operation& operation, Word result, Size word = 0, Size count = 0);
    void forget(const Operation& operation);
    using Place = std::list<Operation>::iterator;
    Place end(Place operation);
    Place cancel(Place operation);
    std::list<Operation> operations_;
    std::deque<Completion> completions_;
    Queue stirring_;
    bool stirred_ = true;
    bool waited_ = false;
};

namespace events {

int open(Guard& guard, Word out);
int read(Guard& guard, Word queue, Ref<Stream> stream, Word number, Word to, Word size, Word tag);
int write(Guard& guard, Word queue, Ref<Stream> stream, Word number, Word from, Word size,
          Word tag);
int receive(Guard& guard, Word queue, Word connection, Word message, Word tag);
int send(Guard& guard, Word queue, Word connection, Word message, Word tag);
int accept(Guard& guard, Word queue, Word listener, Word tag);
int exit(Guard& guard, Word queue, Word process, Word tag);
int watch(Guard& guard, Word queue, Word directory, Word tag);
int post(Guard& guard, Word queue, Word tag);
int cancel(Guard& guard, Word queue, Word tag);
Word wait(Guard& guard, Word queue, Word out, Word count, Size nanoseconds);

}  // namespace events

}  // namespace okweb
