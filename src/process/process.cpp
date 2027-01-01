module openkal.web;
import std;
import :host;
import :memory;
import :object;
import :process;
import :space;
import :sync;
import :types;

namespace okweb {

namespace {

struct Everything {
    Lock lock;
    std::array<Ref<Task>, kTasks> tasks;  // by slot; the first and the page's are nobody's
    std::map<unsigned, Ref<Process>> processes;
    unsigned next_process = 1;
    unsigned next_slot = 1;
    unsigned next_unit = 1;
    Size next_identity = 1;
};

Everything& everything() {
    static Everything* const all = new Everything;
    return *all;
}

thread_local Task* t_running;
thread_local unsigned t_level;

}  // namespace

Task* running() {
    return t_running;
}
unsigned running_level() {
    return t_level;
}
void set_running(Task* task, unsigned level) {
    t_running = task;
    t_level = level;
}

void dismiss_helpers(Task& task) {
    for (Helper& helper : task.helpers) {
        std::atomic_ref<std::uint32_t> state(helper.state);
        std::uint32_t seen = state.load();
        while (seen == Helper::idle || seen == Helper::done)
            if (state.compare_exchange_weak(seen, Helper::gone))
                break;
        word::wake(helper.state, std::numeric_limits<unsigned>::max());
    }
}

Guard::Guard() {
    close();
}

Guard::~Guard() {
    const bool leaves = leaving();
    open();
    if (leaves)
        host::leave();
}

void Guard::open() {
    everything().lock.release(running()->slot);
}
void Guard::close() {
    everything().lock.acquire(running()->slot);
}

Outside::Outside(unsigned who) : who_(who) {
    everything().lock.acquire(who);
}
Outside::Outside(unsigned who, const std::function<void()>& meanwhile) : who_(who) {
    everything().lock.acquire(who, meanwhile);
}
Outside::~Outside() {
    open();
}
void Outside::open() {
    everything().lock.release(who_);
}
void Outside::close() {
    everything().lock.acquire(who_);
}

bool is_locked_here() {
    return Lock::is_mine();
}

void nudge_lock() {
    everything().lock.nudge();
}

Queue::~Queue() {
    // Whoever still waits is woken, and finds that what it waited for is gone.
    wake_all();
    while (first_)
        remove(*first_);
}

void Queue::remove(Task& task) {
    (task.before ? task.before->next : first_) = task.next;
    (task.next ? task.next->before : last_) = task.before;
    task.queue = nullptr;
    task.next = nullptr;
    task.before = nullptr;
}

void Queue::leave(Task& task) {
    remove(task);
    if (task.is_chosen)
        wake(1);
}

Waited Queue::wait(Guard& guard, Size until) {
    Task& task = guard.task();
    if (guard.leaving())
        return Waited::leaving;
    if (until == kNow)
        return Waited::late;
    task.woken = 0;
    task.is_chosen = false;
    task.queue = this;
    task.before = last_;
    task.next = nullptr;
    (last_ ? last_->next : first_) = &task;
    last_ = &task;
    task.ran += host::monotonic() - task.runs_since;
    guard.open();
    std::atomic_ref<std::uint32_t> woken(task.woken);
    while (woken.load() == 0) {
        Size remains = kForever;
        if (until != kForever) {
            const Size now = host::monotonic();
            if (now >= until)
                break;
            remains = until - now;
        }
        word::wait(task.woken, 0, remains);
    }
    guard.close();
    task.runs_since = host::monotonic();
    // The queue may be gone, and the task is in none then.
    if (guard.leaving()) {
        if (task.queue)
            task.queue->leave(task);
        return Waited::leaving;
    }
    if (task.queue)
        task.queue->remove(task);
    return task.is_chosen ? Waited::woken : Waited::late;
}

void Queue::watch(Watcher& watcher) {
    if (!std::ranges::contains(watchers_, &watcher))
        watchers_.push_back(&watcher);
}

unsigned Queue::wake(Size count) {
    unsigned woken = 0;
    for (Watcher* const watcher : watchers_)
        watcher->stirred();
    for (Task* task = first_; task && woken < count; task = task->next) {
        if (task->is_chosen)
            continue;
        task->is_chosen = true;
        std::atomic_ref<std::uint32_t>(task->woken).store(1);
        word::wake(task->woken, 1);
        ++woken;
    }
    return woken;
}

Ref<Process> new_process() {
    Everything& all = everything();
    Ref<Process> process = made<Process>();
    process->number = all.next_process++;
    process->since = host::wall();
    all.processes.emplace(process->number, process);
    return process;
}

Process* process_of(unsigned number) {
    Everything& all = everything();
    const auto found = all.processes.find(number);
    return found == all.processes.end() ? nullptr : found->second.get();
}

namespace {

// A slot nobody has, and nobody holds the lock as.
unsigned free_slot() {
    Everything& all = everything();
    for (unsigned tried = 1; tried < kStore; ++tried) {
        const unsigned slot = all.next_slot;
        all.next_slot = slot + 1 == kStore ? 1 : slot + 1;
        if (all.tasks[slot])
            continue;
        all.lock.admit(slot);
        return slot;
    }
    return 0;
}

}  // namespace

Task* new_task(Process& process) {
    const unsigned slot = free_slot();
    if (!slot)
        return nullptr;
    Everything& all = everything();
    all.tasks[slot] = made<Task>();
    Task& task = *all.tasks[slot];
    task.slot = slot;
    task.process = Ref(&process);
    task.identity = all.next_identity++;
    task.runs_since = host::monotonic();
    ++process.tasks;
    return &task;
}

unsigned new_slot(Task& task) {
    const unsigned slot = free_slot();
    if (slot)
        everything().tasks[slot] = Ref(&task);
    return slot;
}

void end_slot(unsigned slot) {
    everything().tasks[slot] = nullptr;
}

Task* task_of(unsigned slot) {
    return slot < kStore ? everything().tasks[slot].get() : nullptr;
}

void end_task(Task& task) {
    if (task.ended)
        return;
    Process& process = *task.process;
    task.ended = true;
    process.ran += task.ran + host::monotonic() - task.runs_since;
    // A task that was taken away as it waited is waiting still.
    if (task.queue)
        task.queue->leave(task);
    dismiss_helpers(task);
    if (task.stack_size)
        memory::give_back(process, task.stack, task.stack_size);
    --process.tasks;
    process.tasks_end.wake_all();
    if (process.over)
        process.over_queue.wake_all();
    everything().tasks[task.slot] = nullptr;
}

void retire_slot(unsigned slot) {
    everything().lock.retire(slot);
}

void forget_process(unsigned number) {
    everything().processes.erase(number);
}

void end_process(Process& process, int status, int terminated) {
    if (process.over)
        return;
    process.over = true;
    process.status = status;
    process.terminated = terminated;
    // Each task that waits is woken where it waits, and leaves; the others leave as they next call.
    const std::array<Ref<Task>, kTasks>& tasks = everything().tasks;
    for (unsigned slot = 0; slot < tasks.size(); ++slot) {
        const Ref<Task>& task = tasks[slot];
        if (!task || task->slot != slot || task->process.get() != &process)
            continue;
        std::atomic_ref<std::uint32_t>(task->woken).store(1);
        word::wake(task->woken, 1);
        dismiss_helpers(*task);
    }
    process.started.clear();
    process.regions.clear();
    process.handles.remove_all();
    if (terminated == kByItself)
        for (const Ref<Ending>& ending : process.endings)
            ending->program_ended();
    process.endings.clear();
    process.over_queue.wake_all();
    host::ended(process.number, status, terminated);
    // What was to end with it does.
    std::vector<Ref<Process>> bound;
    for (const auto& [number, other] : everything().processes)
        if (other->bound_to == process.number && !other->over)
            bound.push_back(other);
    for (const Ref<Process>& other : bound)
        end_process(*other, cause::ended, kByAnother);
}

void request_end(Process& process, int cause) {
    if (process.over)
        return;
    if (!process.requests)
        return end_process(process, cause, kByAnother);
    process.cause = cause;
    ++process.requested;
    host::request(process.number);
}

Size time_of(const Process& process) {
    Size all = process.ran;
    const Size now = host::monotonic();
    const std::array<Ref<Task>, kTasks>& tasks = everything().tasks;
    for (unsigned slot = 0; slot < tasks.size(); ++slot)
        if (const Ref<Task>& task = tasks[slot];
            task && task->slot == slot && task->process.get() == &process)
            all += task->ran + (task->queue ? 0 : now - task->runs_since);
    return all;
}

Ref<Unit> new_unit() {
    Ref<Unit> unit = made<Unit>();
    unit->number = everything().next_unit++;
    return unit;
}

void each_process(const std::function<void(Process&)>& done) {
    // Whatever is done may end programs, and with them others.
    std::vector<Ref<Process>> all;
    for (const auto& [number, process] : everything().processes)
        if (!process->over)
            all.push_back(process);
    for (const Ref<Process>& process : all)
        done(*process);
}

bool sees(const Process& process, const Process& other) {
    return process.enclosures.empty() ||
           std::ranges::contains(other.enclosures, process.enclosures.back());
}

Size memory_of(const Unit& unit) {
    Size all = 0;
    each_process([&](const Process& process) {
        if (process.unit.get() == &unit)
            all += process.backing.size();
    });
    return all;
}

void end_unit(const Unit& unit, int status, int terminated) {
    each_process([&](Process& process) {
        if (process.unit.get() == &unit)
            end_process(process, status, terminated);
    });
}

Size deadline(Size nanoseconds) {
    if (nanoseconds == kForever)
        return kForever;
    const Size now = host::monotonic();
    return nanoseconds > kForever - 1 - now ? kForever : now + nanoseconds;
}

}  // namespace okweb
