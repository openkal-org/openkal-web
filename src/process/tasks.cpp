module openkal.web;
import std;
import :guest;
import :host;
import :memory;
import :object;
import :process;
import :tasks;
import :types;

namespace okweb::tasks {

int start(Guard& guard, Word entry, Word argument, Word stack_size, Word out) {
    if (!entry)
        return kInvalid;
    constexpr Size kStack = Size{1} << 20;
    const Size size =
        (std::max(as_size(stack_size), kStack) + Space::kUnit - 1) / Space::kUnit * Space::kUnit;
    if (size < as_size(stack_size))
        return kNoMemory;
    Process& process = guard.process();
    const Size stack = memory::take(process, size, Space::kUnit, false);
    if (!stack)
        return kNoMemory;
    Task* const task = new_task(process);
    if (!task) {
        memory::give_back(process, stack, size);
        return kNoMemory;
    }
    task->entry = as_size(entry);
    task->argument = argument;
    task->stack = stack;
    task->stack_size = size;
    if (!guest::give(out, task->identity)) {
        end_task(*task);
        return kInvalid;
    }
    process.started.emplace(task->identity, Ref(task));
    host::start(task->slot);
    return kOk;
}

int join(Guard& guard, Word number) {
    Process& process = guard.process();
    const auto found = process.started.find(as_size(number));
    if (found == process.started.end())
        return kInvalid;
    const Ref<Task> task = found->second;
    if (task.get() == &guard.task())
        return kInvalid;
    process.started.erase(found);
    while (!task->ended)
        if (process.tasks_end.wait(guard, kForever) != Waited::woken)
            return kAgain;
    return kOk;
}

int stack(Guard& guard, Word base, Word size) {
    const Task& task = guard.task();
    return guest::give(base, task.stack) && guest::give(size, task.stack_size) ? kOk : kInvalid;
}

int wait(Guard& guard, Word address, Word expected, Size nanoseconds) {
    std::uint32_t now = 0;
    if (as_size(address) % sizeof now || !host::load(as_size(address), now))
        return kInvalid;
    // Whoever wakes has the lock as it does, so a value that changed since is seen here or wakes.
    // It is what the caller waited for; only a timeout is told as one.
    if (now != static_cast<std::uint32_t>(expected))
        return kOk;
    std::map<Size, std::unique_ptr<Queue>>& words = guard.process().words;
    std::unique_ptr<Queue>& queue = words[as_size(address)];
    if (!queue)
        queue = std::make_unique<Queue>();
    const Waited waited = queue->wait(guard, deadline(nanoseconds ? nanoseconds : kForever));
    const auto found = words.find(as_size(address));
    if (found != words.end() && found->second->empty())
        words.erase(found);
    return waited == Waited::late ? kAgain : kOk;
}

int wake(Guard& guard, Word address, Word count, Word woken) {
    if (as_size(address) % sizeof(std::uint32_t))
        return kInvalid;
    const auto found = guard.process().words.find(as_size(address));
    const Size number =
        found == guard.process().words.end() ? 0 : found->second->wake(as_size(count));
    return !woken || guest::give(woken, number) ? kOk : kInvalid;
}

void sleep(Guard& guard, Size nanoseconds) {
    Queue nobody;
    nobody.wait(guard, deadline(nanoseconds));
}

namespace {

// Waits while the word holds what is expected. A call that is handed on is often over in less time
// than it takes to put a worker to sleep and wake it, and the next one follows at once: it is
// looked for a while before that.
void wait_briefly_awake(std::uint32_t& word, std::uint32_t expected, Size nanoseconds) {
    constexpr int kLooks = 4000;
    const std::atomic_ref<std::uint32_t> state(word);
    for (int look = 0; look < kLooks; ++look)
        if (state.load(std::memory_order_relaxed) != expected)
            return;
    word::wait(word, expected, nanoseconds);
}

}  // namespace

void deeper(Size call) {
    Task& task = *running();
    const unsigned level = running_level();
    Helper* helper = nullptr;
    {
        const Outside lock(task.slot);
        while (task.helpers.size() <= level)
            task.helpers.emplace_back();
        helper = &task.helpers[level];
        helper->call = call;
        const std::uint32_t before =
            std::atomic_ref<std::uint32_t>(helper->state).exchange(Helper::asked);
        if (before == Helper::absent)
            helper->slot = new_slot(task);
        if (before == Helper::gone || !helper->slot)
            helper->state = Helper::gone;
        else if (before == Helper::absent)
            host::deeper(helper->slot, level + 1);
        else
            word::wake(helper->state, 1);
    }
    std::atomic_ref<std::uint32_t> state(helper->state);
    while (state.load() == Helper::asked)
        wait_briefly_awake(helper->state, Helper::asked, kForever);
    if (state.load() == Helper::gone)
        host::leave();
    std::uint32_t seen = Helper::done;
    state.compare_exchange_strong(seen, Helper::idle);
}

void carry_on(unsigned slot, unsigned level) {
    // A program that goes as deep once does so again; a worker is kept for a while.
    constexpr Size kPatience = 1'000'000'000;
    Task* task = nullptr;
    {
        const Outside lock(slot);
        task = task_of(slot);
        if (!task)
            return;
        set_running(task, level);
    }
    Helper& helper = task->helpers[level - 1];
    std::atomic_ref<std::uint32_t> state(helper.state);
    for (;;) {
        host::resume(helper.call);
        state.store(Helper::done);
        word::wake(helper.state, 1);
        const Size until = host::monotonic() + kPatience;
        std::uint32_t seen = state.load();
        for (; seen != Helper::asked && seen != Helper::gone; seen = state.load()) {
            const Size now = host::monotonic();
            if (now < until) {
                wait_briefly_awake(helper.state, seen, until - now);
                continue;
            }
            if (seen == Helper::idle) {
                const Outside lock(slot);
                if (state.compare_exchange_strong(seen, Helper::absent)) {
                    helper.slot = 0;
                    break;
                }
            }
        }
        if (seen != Helper::asked)
            return;
    }
}

void helper_left(unsigned slot, unsigned level, int cause) {
    set_running(nullptr);
    const Outside lock(slot);
    Task* const task = task_of(slot);
    if (!task)
        return;
    if (cause)
        end_process(*task->process, cause, kByAnother);
    // Whoever waits for a call that was not finished leaves as well.
    if (Helper& helper = task->helpers[level - 1]; helper.slot == slot) {
        std::uint32_t seen = Helper::asked;
        if (std::atomic_ref<std::uint32_t>(helper.state)
                .compare_exchange_strong(seen, Helper::gone))
            word::wake(helper.state, 1);
    }
    end_slot(slot);
}

}  // namespace okweb::tasks
