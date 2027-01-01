// What waits for bytes, and what it gets.
import std;
import mcpplibs.mtest;
import openkal.web;

using namespace okweb;
using mcpplibs::mtest::UTest;

namespace {

Size address(const void* at) {
    return reinterpret_cast<Size>(at);
}

// Another program's task, on a thread of its own, that waits at a queue.
class Waiting {
public:
    Waiting(Queue& queue, Size until) {
        {
            const Outside lock;
            process_ = new_process();
            // It outlasts what ends it: the thread goes on for a moment.
            task_ = Ref(new_task(*process_));
        }
        thread_ = std::thread([this, &queue, until] {
            set_running(task_.get());
            Guard guard;
            // Whoever has the lock after this finds the task in the queue.
            is_there_ = true;
            is_there_.notify_one();
            waited_ = queue.wait(guard, until);
        });
        is_there_.wait(false);
    }
    Task& task() {
        return *task_;
    }
    Waited waited() {
        thread_.join();
        return waited_;
    }
private:
    Ref<Process> process_;
    Ref<Task> task_;
    std::thread thread_;
    std::atomic<bool> is_there_ = false;
    Waited waited_ = Waited::leaving;
};

// A read that is cancelled while it is carried out, as another task may do.
struct Slow final : Stream {
    Word read(Guard&, Size, Size, Size) override {
        ++reads;
        cancelled = events->cancel(7);
        return result;
    }
    Word write(Guard&, Size, Size, Size) override {
        return -kInvalid;
    }
    Events* events = nullptr;
    Word result = 0;
    int cancelled = kNotFound;
    int reads = 0;
};

}  // namespace

static UTest cases{"stream", [] {
                       using namespace mcpplibs::mtest;

                       "where a task that was chosen is taken away, another is chosen"_test = [] {
                           constexpr Size kSeconds = 10'000'000'000;
                           Queue queue;
                           Waiting first(queue, kForever);
                           Waiting second(queue, host::monotonic() + kSeconds);
                           {
                               const Outside lock;
                               expect(queue.wake(1) == 1);
                               end_task(first.task());
                           }
                           expect(second.waited() == Waited::woken);
                           first.waited();
                           const Outside lock;
                           expect(queue.empty());
                       };

                       "a task is chosen once"_test = [] {
                           Queue queue;
                           Waiting only(queue, kForever);
                           {
                               const Outside lock;
                               expect(queue.wake(1) == 1);
                               expect(queue.wake(1) == 0);
                           }
                           expect(only.waited() == Waited::woken);
                       };

                       "a short write to a pipe is there as a whole or not at all"_test = [] {
                           const Ref<Pipe> pipe = made<Pipe>();
                           PipeEnd reading(pipe, false);
                           PipeEnd writing(pipe, true);
                           std::vector<char> bytes(Pipe::kRoom, 'x');
                           Guard guard;
                           const Size at = address(bytes.data());
                           const Word most = static_cast<Word>(Pipe::kRoom) - 100;
                           expect(writing.write(guard, at, Pipe::kRoom - 100, kNow) == most);
                           expect(writing.write(guard, at, 101, kNow) == -kAgain);
                           expect(writing.write(guard, at, 100, kNow) == 100);
                           expect(reading.read(guard, at, 100, kNow) == 100);
                           // A longer one goes in parts.
                           expect(writing.write(guard, at, 5000, kNow) == 100);
                       };

                       "an operation is cancelled while it is carried out"_test = [] {
                           for (const Word result : {Word{-kAgain}, Word{3}}) {
                               const Ref<Events> events = made<Events>();
                               const Ref<Slow> slow = made<Slow>();
                               slow->events = events.get();
                               slow->result = result;
                               Guard guard;
                               expect(events->submit(
                                          {.sort = Events::Sort::read, .tag = 7, .object = slow}) ==
                                      kOk);
                               std::array<Completion, 2> done{};
                               expect(events->wait(guard, static_cast<Word>(address(done.data())),
                                                   2, kNow) == 1);
                               expect(slow->cancelled == kOk);
                               expect(slow->reads == 1);
                               expect(done[0].tag == 7u);
                               // What was read by then is not lost.
                               expect(done[0].result == (result < 0 ? -kClosed : result));
                               expect(events->wait(guard, static_cast<Word>(address(done.data())),
                                                   2, kNow) == 0);
                           }
                       };
                   }};
