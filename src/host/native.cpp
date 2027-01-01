// The host in a program of this machine, for tests: the program that is linked with this module is
// the program, its tasks are threads, and its memory is a range of its own addresses.
module;
#if !defined(__wasm__)
#include <fcntl.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

module openkal.web;
import std;
import :files;
import :host;
import :page;
import :process;
import :store;
import :stream;
import :types;
import :volume;

#if !defined(__wasm__)

extern "C" char** environ;

namespace okweb {

namespace {

constexpr Size kMemory = Size{8} << 30;

Size clock_of(clockid_t which) {
    timespec now{};
    ::clock_gettime(which, &now);
    return static_cast<Size>(now.tv_sec) * 1'000'000'000 + static_cast<Size>(now.tv_nsec);
}

// Where a thread's task leaves to.
thread_local jmp_buf t_left;

// A task whose thread is gone, and not before: its stack is the program's memory.
void wait_for(pthread_t thread, unsigned slot) {
    std::thread([thread, slot] {
        ::pthread_join(thread, nullptr);
        page::over(slot);
    }).detach();
}

std::string text_of(const char* path) {
    std::ifstream file(path);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

page::Bytes bytes(std::string_view text) {
    return {text.data(), text.size()};
}

// A file of this machine, where one is named for the volume to be kept in.
class Kept final : public host::Medium {
public:
    explicit Kept(const char* path) {
        if (path)
            file_ = ::open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    }
    bool is_there() const {
        return file_ >= 0;
    }
    Size size() override {
        struct stat told{};
        return ::fstat(file_, &told) ? 0 : static_cast<Size>(told.st_size);
    }
    bool resize(Size size) override {
        return ::ftruncate(file_, static_cast<off_t>(size)) == 0;
    }
    bool read(Size at, std::span<std::byte> to) override {
        return ::pread(file_, to.data(), to.size(), static_cast<off_t>(at)) ==
               static_cast<ssize_t>(to.size());
    }
    bool write(Size at, std::span<const std::byte> from) override {
        return ::pwrite(file_, from.data(), from.size(), static_cast<off_t>(at)) ==
               static_cast<ssize_t>(from.size());
    }
    bool flush() override {
        return ::fdatasync(file_) == 0;
    }
private:
    int file_ = -1;
};

Size number_of(const char* variable, Size otherwise) {
    const char* const text = ::getenv(variable);
    return text ? std::strtoull(text, nullptr, 10) : otherwise;
}

// The volume of OPENKAL_WEB_VOLUME; OPENKAL_WEB_MEMORY is what of it may be in memory.
void open_volume() {
    auto& kept = static_cast<Kept&>(host::medium());
    volume().limit(number_of("OPENKAL_WEB_MEMORY", volume().limit()));
    if (!kept.is_there())
        return;
    if (const int error = store().open(kept, Size{16} << 30, true)) {
        ::fprintf(stderr, "openkal-web: the volume cannot be opened: %d\n", error);
        ::abort();
    }
    std::thread([] { store().run(); }).detach();
}

// The program is begun as whatever is linked with this is loaded, before anything of it runs.
struct Begin {
    Begin() {
        void* const memory = ::mmap(nullptr, kMemory, PROT_READ | PROT_WRITE,
                                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (memory == MAP_FAILED)
            ::abort();
        const Size start = reinterpret_cast<Size>(memory);
        open_volume();
        const unsigned program = page::new_program();
        const std::string line = text_of("/proc/self/cmdline");
        for (std::size_t at = 0; at < line.size(); at = line.find('\0', at) + 1)
            page::argument(program, bytes(line.c_str() + at));
        for (char** variable = environ; variable && *variable; ++variable) {
            const std::string_view whole(*variable);
            const std::size_t equals = whole.find('=');
            if (equals != whole.npos)
                page::variable(program, bytes(whole.substr(0, equals)),
                               bytes(whole.substr(equals + 1)));
        }
        page::directory(program, bytes("/work"), bytes("/work"));
        page::directory(program, bytes("/"), bytes("/"));
        page::image(program, bytes("/program"));
        for (unsigned which = 0; which < 3; ++which)
            page::stream(program, which, page::new_outlet());
        const unsigned slot = page::begin(program, start, start, 0, start + kMemory);
        Task* const task = task_of(slot);
        // The first thread has the stack it was started with.
        pthread_attr_t attributes;
        void* base = nullptr;
        std::size_t size = 0;
        ::pthread_getattr_np(::pthread_self(), &attributes);
        ::pthread_attr_getstack(&attributes, &base, &size);
        ::pthread_attr_destroy(&attributes);
        task->stack = reinterpret_cast<Size>(base);
        task->stack_size = size;
        set_running(task);
    }
};
const Begin g_begin [[gnu::init_priority(200)]];

}  // namespace

bool host::read(void* to, Size from, Size size) {
    if (!from)
        return false;
    std::memcpy(to, reinterpret_cast<const void*>(from), size);
    return true;
}
bool host::write(Size to, const void* from, Size size) {
    if (!to)
        return false;
    std::memcpy(reinterpret_cast<void*>(to), from, size);
    return true;
}
bool host::clear(Size to, Size size) {
    std::memset(reinterpret_cast<void*>(to), 0, size);
    return true;
}
bool host::load(Size address, std::uint32_t& value) {
    if (!address)
        return false;
    value = std::atomic_ref(*reinterpret_cast<std::uint32_t*>(address)).load();
    return true;
}
bool host::reach(Size) {
    return true;
}

Size host::monotonic() {
    return clock_of(CLOCK_MONOTONIC);
}
Size host::wall() {
    return clock_of(CLOCK_REALTIME);
}
Size host::granularity() {
    return 1;
}
void host::random(void* to, Size size) {
    if (::getrandom(to, size, 0) != static_cast<ssize_t>(size))
        ::abort();
}
unsigned host::parallelism() {
    return std::thread::hardware_concurrency();
}
unsigned host::cores() {
    return 0;
}

Word host::enter(Size address, Word first, Word second, Size) {
    return reinterpret_cast<Word (*)(Word, Word)>(address)(first, second);
}

// A machine's program has the stacks it asks for.
void host::resume(Size) {}
void host::deeper(unsigned, unsigned) {}

void host::leave() {
    ::longjmp(t_left, 1);
}

void host::start(unsigned slot) {
    const Task& task = *task_of(slot);
    pthread_attr_t attributes;
    ::pthread_attr_init(&attributes);
    ::pthread_attr_setstack(&attributes, reinterpret_cast<void*>(task.stack), task.stack_size);
    pthread_t thread{};
    const auto body = [](void* given) -> void* {
        if (::setjmp(t_left) == 0)
            page::run(static_cast<unsigned>(reinterpret_cast<Size>(given)));
        return nullptr;
    };
    if (::pthread_create(&thread, &attributes, body, reinterpret_cast<void*>(Size{slot})) != 0)
        ::abort();
    ::pthread_attr_destroy(&attributes);
    wait_for(thread, slot);
}

void host::output() {
    std::array<std::byte, 65536> some;
    unsigned outlet = 0;
    while (const std::size_t size = next_output(some, outlet))
        for (std::size_t done = 0; done < size;) {
            const ssize_t now = ::write(outlet == 3 ? 2 : 1, some.data() + done, size - done);
            if (now <= 0)
                return;
            done += static_cast<std::size_t>(now);
        }
}

// There is one program here, and none can be started beside it.
void host::spawn(unsigned process) {
    std::thread([process] { page::refused(process, kNotSupported); }).detach();
}
void host::copy(unsigned process) {
    std::thread([process] { page::refused(process, kNotSupported); }).detach();
}
void host::outside(unsigned) {}
void host::secret(unsigned) {}
void host::request(unsigned process) {
    std::thread([process] { page::requested(process); }).detach();
}
void host::count(unsigned, Size address) {
    std::atomic_ref(*reinterpret_cast<std::uint32_t*>(address)).fetch_add(1);
}
void host::ended(unsigned, int status, int terminated) {
    constexpr int kEnded = 128;
    const int code = terminated ? kEnded + status : status;
    if (!store().is_there())
        ::_exit(code);
    // The lock is held here, and what is left is written by who needs it.
    store().finish();
    std::thread([code] {
        while (store().is_running())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ::_exit(code);
    }).detach();
}

host::Medium& host::medium() {
    static Kept* const kept = new Kept(::getenv("OPENKAL_WEB_VOLUME"));
    return *kept;
}

}  // namespace okweb

#endif
