module openkal.web;
import std;
import :connections;
import :files;
import :host;
import :loader;
import :memory;
import :object;
import :page;
import :process;
import :programs;
import :secrets;
import :store;
import :stream;
import :types;
import :volume;

namespace okweb::page {

namespace {

std::map<unsigned, Ref<Outlet>>& outlets() {
    static auto* const all = new std::map<unsigned, Ref<Outlet>>;
    return *all;
}

Outlet* outlet_of(unsigned number) {
    const auto found = outlets().find(number);
    return found == outlets().end() ? nullptr : found->second.get();
}

Terminal* terminal_of(unsigned number) {
    Outlet* const outlet = outlet_of(number);
    return outlet ? outlet->terminal() : nullptr;
}

unsigned next_outlet() {
    static unsigned given = 0;
    return ++given;
}

Volume::Found found(Bytes path, Volume::Way way = {}) {
    return volume().walk(volume().root(), path.text(), way);
}

// The name itself, be it a link.
constexpr Volume::Way kItself{.follow_last = false};

std::span<const std::byte> span_of(Bytes bytes) {
    return {static_cast<const std::byte*>(bytes.at), bytes.size};
}

}  // namespace

namespace {

// Puts a node at a name, in place of what had it, unless that is a directory; the directories of
// the name are made.
int put(std::string_view path, Ref<Node> node) {
    const std::size_t slash = path.rfind('/');
    const std::string_view name = path.substr(slash == path.npos ? 0 : slash + 1);
    const Ref<Directory> directory =
        volume().make_directories(slash == path.npos ? std::string_view{} : path.substr(0, slash));
    if (!directory || name.empty())
        return kInvalid;
    const Node* const there = directory->find(name);
    if (there && there->kind == kind::directory)
        return kIsDirectory;
    directory->remove(name);
    directory->add(name, std::move(node));
    return kOk;
}

}  // namespace

namespace {

std::map<unsigned, Ref<File>>& files() {
    static auto* const all = new std::map<unsigned, Ref<File>>;
    return *all;
}

unsigned hold(Ref<File> file) {
    static unsigned given = 0;
    files().emplace(++given, std::move(file));
    return given;
}

Ref<File> held(unsigned number) {
    const auto found = files().find(number);
    return found == files().end() ? Ref<File>() : found->second;
}

}  // namespace

unsigned new_file(bool executable) {
    const Outside lock;
    const Ref<File> file = made<File>();
    file->executable = executable;
    const unsigned number = hold(file);
    volume().unfinished().add(std::to_string(number), file);
    return number;
}

int add_to_file(unsigned number, Bytes bytes) {
    Outside lock;
    const Ref<File> file = held(number);
    if (!file)
        return kInvalid;
    constexpr Size kPiece = Size{1} << 20;
    std::span<const std::byte> left = span_of(bytes);
    while (!left.empty()) {
        const auto piece = left.first(std::min<std::size_t>(left.size(), kPiece));
        bool waited = false;
        int error = store().make_room(lock, piece.size(), waited);
        if (!error)
            error = file->contents.write(file->contents.size(), piece);
        if (error)
            return error;
        file->was_modified();
        left = left.subspan(piece.size());
    }
    return kOk;
}

int name_file(unsigned number, Bytes path) {
    const Outside lock;
    const Ref<File> file = held(number);
    if (!file)
        return kInvalid;
    if (const int error = put(path.text(), file))
        return error;
    volume().unfinished().remove(std::to_string(number));
    return kOk;
}

int open_file(Bytes path) {
    const Outside lock;
    const Volume::Found at = found(path);
    if (at.error || !at.node)
        return -(at.error ? at.error : kNotFound);
    if (at.node->kind != kind::file)
        return -kIsDirectory;
    return static_cast<int>(hold(at.node.as<File>()));
}

Size length_of(unsigned number) {
    const Outside lock;
    const Ref<File> file = held(number);
    return file ? file->contents.size() : 0;
}

void close_file(unsigned number) {
    const Outside lock;
    volume().unfinished().remove(std::to_string(number));
    files().erase(number);
}

int put_link(Bytes path, Bytes target) {
    const Outside lock;
    return put(path.text(), made<Link>(std::string(target.text())));
}

int put_directory(Bytes path) {
    const Outside lock;
    return volume().make_directories(path.text()) ? kOk : kInvalid;
}

int rename(Bytes from, Bytes to) {
    const Outside lock;
    const Volume::Found at = found(from, kItself);
    if (at.error || !at.node || at.node->kind == kind::directory)
        return at.error ? at.error : at.node ? kIsDirectory : kNotFound;
    if (found(to, kItself).node == at.node)
        return kOk;
    if (const int error = put(to.text(), at.node))
        return error;
    at.directory->remove(at.name);
    return kOk;
}

int remove(Bytes path) {
    const Outside lock;
    const Volume::Found at = found(path, kItself);
    if (at.error || !at.node || at.node->kind == kind::directory)
        return at.error ? at.error : at.node ? kIsDirectory : kNotFound;
    at.directory->remove(at.name);
    return kOk;
}

Word file_size(Bytes path) {
    const Outside lock;
    const Volume::Found at = found(path);
    if (at.error || !at.node)
        return -(at.error ? at.error : kNotFound);
    if (at.node->kind != kind::file)
        return -kIsDirectory;
    return static_cast<Word>(at.node.as<File>()->contents.size());
}

namespace {

Word read_from(Outside& lock, File& file, Size offset, void* to, std::size_t size) {
    bool waited = false;
    if (const int error = store().fetch(lock, file, offset, size, false, waited))
        return -error;
    if (offset >= file.contents.size())
        return 0;
    const Size now = std::min<Size>(size, file.contents.size() - offset);
    const int error =
        file.contents.read(offset, {static_cast<std::byte*>(to), static_cast<std::size_t>(now)});
    return error ? -error : static_cast<Word>(now);
}

}  // namespace

Word read_file(unsigned number, Size offset, void* to, std::size_t size) {
    Outside lock;
    const Ref<File> file = held(number);
    return file ? read_from(lock, *file, offset, to, size) : -kInvalid;
}

unsigned new_outlet() {
    const Outside lock;
    const unsigned number = next_outlet();
    outlets().emplace(number, made<Outlet>(number));
    return number;
}

unsigned new_inlet() {
    const Outside lock;
    const unsigned number = next_outlet();
    outlets().emplace(number, made<Inlet>(number));
    return number;
}

unsigned new_terminal(unsigned columns, unsigned rows) {
    const Outside lock;
    const unsigned number = next_outlet();
    outlets().emplace(number, made<Terminal>(number, columns, rows));
    return number;
}

std::size_t output(void* to, std::size_t room, unsigned& outlet) {
    const Outside lock;
    return next_output({static_cast<std::byte*>(to), room}, outlet);
}

void taken(unsigned outlet, Size size) {
    const Outside lock;
    if (Outlet* const found = outlet_of(outlet))
        found->taken(size);
}

void given(unsigned stream, Bytes bytes) {
    const Outside lock;
    if (Outlet* const found = outlet_of(stream))
        found->given(span_of(bytes));
}

void resized(unsigned terminal, unsigned columns, unsigned rows) {
    const Outside lock;
    if (Terminal* const found = terminal_of(terminal))
        found->resized(columns, rows);
}

void close(unsigned stream) {
    const Outside lock;
    if (Outlet* const found = outlet_of(stream))
        found->closed();
    outlets().erase(stream);
}

void secrets(bool there) {
    const Outside lock;
    okweb::secrets::set_there(there);
}

std::size_t secret_asked(unsigned number, char* to, std::size_t room) {
    const Outside lock;
    std::string asked = okweb::secrets::asked(number);
    const std::size_t size = asked.size();
    std::copy_n(asked.data(), std::min(room, size), to);
    okweb::secrets::wipe(asked);
    return size;
}

void secret_answer(unsigned number, int error, std::span<char> bytes) {
    const Outside lock;
    okweb::secrets::answer(number, error, bytes);
}

void outside(bool there) {
    const Outside lock;
    connections::set_outside(there);
}

Way way(unsigned number) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    if (!passage)
        return {Way::State::gone, {}};
    passage->told = false;
    const Way::State state = passage->over       ? Way::State::over
                             : passage->datagram ? Way::State::datagram
                             : passage->opened   ? Way::State::open
                                                 : Way::State::opening;
    return {state, passage->to};
}

void way_opened(unsigned number, int error, const Address& local) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    if (!passage || !passage->end)
        return;
    passage->opened = error;
    if (!error) {
        passage->end->peer = local;
        passage->end->readable()->watch(*passage);
        passage->end->writable()->watch(*passage);
    }
    passage->opened_queue.wake_all();
}

int way_take(unsigned number, void* to, std::size_t room) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    if (!passage || !passage->end)
        return -1;
    const std::size_t taken = passage->end->take({static_cast<std::byte*>(to), room});
    return taken || !passage->end->drained() ? static_cast<int>(taken) : -1;
}

std::size_t way_give(unsigned number, Bytes bytes) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    return passage && passage->end ? passage->end->give(span_of(bytes)) : bytes.size;
}

void way_finished(unsigned number) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    if (passage && passage->end)
        passage->end->shutdown(direction::write);
}

void way_end(unsigned number) {
    const Outside lock;
    connections::end_passage(number);
}

bool way_unheard(unsigned number) {
    const Outside lock;
    const Passage* const passage = connections::passage_of(number);
    return !passage || !passage->end || passage->end->unheard();
}

int way_letter(unsigned number, void* to, std::size_t room, Address& address) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    if (!passage || passage->letters.empty())
        return -1;
    const Datagram::Letter letter = std::move(passage->letters.front());
    passage->letters.pop_front();
    const std::size_t size = std::min(room, letter.bytes.size());
    std::copy_n(letter.bytes.data(), size, static_cast<char*>(to));
    address = letter.from;
    return static_cast<int>(size);
}

void way_came(unsigned number, Bytes bytes, const Address& from) {
    const Outside lock;
    Passage* const passage = connections::passage_of(number);
    Datagram* const datagram = passage ? passage->datagram : nullptr;
    if (!datagram || datagram->letters.size() >= Datagram::kWaiting)
        return;
    datagram->letters.push_back({std::string(bytes.text()), from});
    datagram->arrived.wake(1);
}

unsigned new_program() {
    const Outside lock;
    const Ref<Process> process = new_process();
    process->unit = new_unit();
    return process->number;
}

void argument(unsigned program, Bytes value) {
    const Outside lock;
    if (Process* const process = process_of(program))
        process->arguments.emplace_back(value.text());
}

void variable(unsigned program, Bytes name, Bytes value) {
    const Outside lock;
    if (Process* const process = process_of(program))
        process->variables.emplace_back(name.text(), value.text());
}

void directory(unsigned program, Bytes name, Bytes path) {
    const Outside lock;
    const Ref<Directory> directory = volume().make_directories(path.text());
    Process* const process = process_of(program);
    if (process && directory)
        process->preopens.push_back({std::string(name.text()), 0, made<OpenDirectory>(directory)});
}

void image(unsigned program, Bytes name) {
    const Outside lock;
    if (Process* const process = process_of(program))
        process->image = name.text();
}

int file(unsigned program, Bytes path) {
    const Outside lock;
    Process* const process = process_of(program);
    if (!process)
        return kInvalid;
    programs::Program from =
        programs::program_at(found(path),
                             volume().walk(volume().root(), path.text(), {.follow_last = false}));
    if (from.error) {
        process->image = std::move(from.path);
        return from.error;
    }
    programs::say(std::move(from), *process);
    return kOk;
}

void stream(unsigned program, unsigned which, unsigned outlet) {
    const Outside lock;
    Process* const process = process_of(program);
    Outlet* const found = outlet_of(outlet);
    if (!process || !found || which >= std::size(process->streams))
        return;
    process->streams[which] = process->handles.add(Handle::stream, Ref<Object>(found));
    if (Terminal* const terminal = found->terminal())
        terminal->foreground = process->unit;
}

unsigned begin_copy(unsigned program) {
    const Outside lock;
    Process* const process = process_of(program);
    if (!process || !process->within)
        return 0;
    Task* const task = new_task(*process);
    if (!task)
        return 0;
    const auto [entry, argument, stack] = *process->within;
    process->within.reset();
    task->ends_program = true;
    task->entry = entry;
    task->argument = argument;
    task->stack = stack;  // the caller's to give, and of no length that it said
    process->over = false;
    process->begun = kOk;
    process->begun_queue.wake_all();
    return task->slot;
}

unsigned begin(unsigned program, Size base, Size end, Size entry, Size limit) {
    const Outside lock;
    Process* const process = process_of(program);
    if (!process)
        return 0;
    process->base = base;
    process->end = end;
    process->entry = entry;
    process->space.begin(end, limit);
    process->backing.add(0, end);
    constexpr Size kStack = Size{8} << 20;
    const Size stack = process->space.take(kStack, Space::kUnit);
    Task* const task = stack ? new_task(*process) : nullptr;
    if (!task)
        return 0;
    task->is_program = true;
    task->stack = stack;
    task->stack_size = kStack;
    process->backing.add(stack, kStack);
    process->file = {};
    process->over = false;
    process->begun = kOk;
    process->begun_queue.wake_all();
    return task->slot;
}

void unclean(unsigned program, Size from, Size to) {
    const Outside lock;
    if (Process* const process = process_of(program))
        process->backing.add_foreign(from, to - from);
}

void end(unsigned program) {
    const Outside lock;
    if (Process* const process = process_of(program))
        end_process(*process, cause::ended, kByAnother);
}

namespace {

File* file_of(unsigned program) {
    const Process* const process = process_of(program);
    return process ? static_cast<File*>(process->file.get()) : nullptr;
}

}  // namespace

Size program_file_size(unsigned program) {
    const Outside lock;
    const File* const file = file_of(program);
    return file ? file->contents.size() : 0;
}

Size program_file_identity(unsigned program) {
    const Outside lock;
    const File* const file = file_of(program);
    return file ? file->identity : 0;
}

Size program_file_changed(unsigned program) {
    const Outside lock;
    const File* const file = file_of(program);
    return file ? file->changed : 0;
}

Word read_program_file(unsigned program, Size offset, void* to, std::size_t size) {
    Outside lock;
    const Ref<File> file(file_of(program));
    return file ? read_from(lock, *file, offset, to, size) : 0;
}

std::size_t started_as(unsigned program, char* to, std::size_t room) {
    const Outside lock;
    const Process* const process = process_of(program);
    if (!process || process->arguments.empty())
        return 0;
    const std::string& name = process->arguments.front();
    std::copy_n(name.data(), std::min(room, name.size()), to);
    return name.size();
}

std::size_t led_to(unsigned program, char* to, std::size_t room) {
    const Outside lock;
    const Process* const process = process_of(program);
    if (!process)
        return 0;
    std::copy_n(process->image.data(), std::min(room, process->image.size()), to);
    return process->image.size();
}

std::size_t translations(unsigned program, char* to, std::size_t room) {
    const Outside lock;
    const Process* const process = process_of(program);
    const auto variable = [&](std::string_view name) {
        if (process)
            for (const auto& [called, value] : process->variables)
                if (called == name)
                    return value;
        return std::string{};
    };
    std::string name = variable("OKBC_CACHE");
    if (name.empty()) {
        std::string caches = variable("XDG_CACHE_HOME");
        if (caches.empty())
            caches = variable("HOME") + "/.cache";
        name = caches + "/okbc/translated";
    }
    std::copy_n(name.data(), std::min(room, name.size()), to);
    return name.size();
}

void refused(unsigned program, int error) {
    const Outside lock;
    Process* const process = process_of(program);
    if (!process)
        return;
    process->begun = error;
    process->begun_queue.wake_all();
}

void requested(unsigned program) {
    const Outside lock;
    Process* const process = process_of(program);
    if (!process || process->over)
        return;
    host::count(program, process->requests);
    const auto waiting = process->words.find(process->requests);
    if (waiting != process->words.end())
        waiting->second->wake_all();
}

Range written_memory(unsigned program, Size from) {
    const Outside lock;
    const Process* const process = process_of(program);
    return process ? process->backing.written(from) : Range{};
}

void forget(unsigned program) {
    const Outside lock;
    forget_process(program);
}

void run(unsigned slot) {
    Task* task = nullptr;
    {
        const Outside lock(slot);
        task = task_of(slot);
        set_running(task);
    }
    if (!task)
        return;
    const Size stack = task->stack + task->stack_size;
    if (!host::reach(stack))
        return failed(slot, cause::memory);
    if (task->is_program)
        loader::run(stack);
    host::enter(task->entry, task->argument, 0, stack);
    if (task->ends_program) {
        const Outside lock(slot);
        end_process(*task->process, 0, kByItself);
    }
}

void over(unsigned slot) {
    const Outside lock(slot);
    set_running(nullptr);
    if (Task* const task = task_of(slot))
        end_task(*task);
}

void failed(unsigned slot, int cause) {
    const Outside lock(slot);
    set_running(nullptr);
    Task* const task = task_of(slot);
    if (!task)
        return;
    end_process(*task->process, cause, kByAnother);
    end_task(*task);
}

bool is_broken() {
    return is_locked_here();
}

void retire(unsigned slot) {
    const Outside lock;
    Task* const task = task_of(slot);
    if (!task)
        return;
    retire_slot(slot);
    if (task->slot == slot)
        end_task(*task);
    else
        end_slot(slot);
}

}  // namespace okweb::page
