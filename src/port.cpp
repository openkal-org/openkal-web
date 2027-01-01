// What okal asks of a page: functions its worker gives this module as it is instantiated.
//
// An address of a program is passed as the 32 bits it has here; one with more is refused before.
#include <stdint.h>
import std;
import okal;

#if defined(__wasm__)

namespace {

extern "C" {
[[clang::import_module("host"), clang::import_name("read")]] int page_read(void* to, uint32_t from,
                                                                           uint32_t size);
[[clang::import_module("host"), clang::import_name("write")]] int
page_write(uint32_t to, const void* from, uint32_t size);
[[clang::import_module("host"), clang::import_name("clear")]] int page_clear(uint32_t to,
                                                                             uint32_t size);
[[clang::import_module("host"), clang::import_name("load")]] int page_load(uint32_t address,
                                                                           uint32_t* value);
[[clang::import_module("host"), clang::import_name("reach")]] int page_reach(double end);
[[clang::import_module("host"), clang::import_name("monotonic")]] double page_monotonic();
[[clang::import_module("host"), clang::import_name("wall")]] double page_wall();
[[clang::import_module("host"), clang::import_name("granularity")]] double page_granularity();
[[clang::import_module("host"), clang::import_name("random")]] void page_random(void* to,
                                                                                uint32_t size);
[[clang::import_module("host"), clang::import_name("parallelism")]] unsigned page_parallelism();
[[clang::import_module("host"), clang::import_name("enter")]] int64_t
page_enter(uint32_t address, int64_t first, int64_t second, uint32_t stack);
[[clang::import_module("host"), clang::import_name("resume")]] void page_resume(uint32_t call);
[[clang::import_module("host"), clang::import_name("deeper")]] void page_helper(unsigned slot,
                                                                                unsigned level);
[[noreturn, clang::import_module("host"), clang::import_name("leave")]] void page_leave();
[[clang::import_module("host"), clang::import_name("start")]] void page_start(unsigned slot);
[[clang::import_module("host"), clang::import_name("output")]] void page_written();
[[clang::import_module("host"), clang::import_name("spawn")]] void page_spawn(unsigned process);
[[clang::import_module("host"), clang::import_name("copy")]] void page_copy(unsigned process);
[[clang::import_module("host"), clang::import_name("request")]] void page_request(unsigned process);
[[clang::import_module("host"), clang::import_name("count")]] void page_count(unsigned process,
                                                                              uint32_t address);
[[clang::import_module("host"), clang::import_name("outside")]] void page_outside(unsigned passage);
[[clang::import_module("host"), clang::import_name("secret")]] void page_secret(unsigned number);
[[clang::import_module("host"), clang::import_name("ended")]] void
page_ended(unsigned process, int status, int terminated);
[[clang::import_module("host"), clang::import_name("store_size")]] double page_store_size();
[[clang::import_module("host"), clang::import_name("store_resize")]] int
page_store_resize(double size);
[[clang::import_module("host"), clang::import_name("store_read")]] int
page_store_read(double at, void* to, uint32_t size);
[[clang::import_module("host"), clang::import_name("store_write")]] int
page_store_write(double at, const void* from, uint32_t size);
[[clang::import_module("host"), clang::import_name("store_flush")]] int page_store_flush();
}

using okal::Size;

constexpr Size kMemory = Size{1} << 32;

bool within(Size address, Size size) {
    return address < kMemory && size <= kMemory - address;
}

// What the page has for the memories of all programs, and what of it none has; 0 where each has as
// much as it asks for.
std::atomic<Size> g_shared, g_left;

extern "C" [[gnu::used]] void page_shared(double all, double left) {
    g_left = static_cast<Size>(left);
    g_shared = static_cast<Size>(all);
}

}  // namespace

namespace okal {

bool port::read(void* to, Size from, Size size) {
    return within(from, size) &&
           page_read(to, static_cast<uint32_t>(from), static_cast<uint32_t>(size));
}
bool port::write(Size to, const void* from, Size size) {
    return within(to, size) &&
           page_write(static_cast<uint32_t>(to), from, static_cast<uint32_t>(size));
}
bool port::clear(Size to, Size size) {
    return within(to, size) && page_clear(static_cast<uint32_t>(to), static_cast<uint32_t>(size));
}
bool port::load(Size address, std::uint32_t& value) {
    return within(address, sizeof value) && page_load(static_cast<uint32_t>(address), &value);
}
// What was provided is there, so that only what is not the program's is refused above.
bool port::has_lacked() {
    return false;
}
// A program has one memory, which grows as far as it is used; the kernel clears what it gives out
// again, and nothing tells one page of it from another.
bool port::provide(unsigned, Size begin, Size size) {
    const Size end = begin + size;
    return end <= kMemory && page_reach(static_cast<double>(end));
}
bool port::withdraw(unsigned, Size, Size) {
    return false;
}
bool port::protect(unsigned, Size, Size, Rights) {
    return false;
}
bool port::map(unsigned, Size, Size, std::shared_ptr<Paged>, Size) {
    return false;
}
bool port::memory(Size& all, Size& free) {
    all = g_shared.load(), free = g_left.load();
    return all != 0;
}
// The kernel's memory has its size from the beginning. A part of it is kept for what is under way
// when the rest is used up: `operator new' gives that back first, and here it is taken again.
namespace {
void* g_kept = nullptr;
void give_kept() {
    if (!g_kept)
        __builtin_trap();
    std::free(std::exchange(g_kept, nullptr));
}
}  // namespace
bool port::is_short() {
    constexpr std::size_t kKept = std::size_t{1} << 20;
    if (g_kept)
        return false;
    std::set_new_handler(give_kept);
    g_kept = std::malloc(kKept);
    return !g_kept;
}

Size port::monotonic() {
    // The workers' clocks were set apart by microseconds: what one has read, no other is behind.
    static std::atomic<Size> latest{0};
    const Size now = static_cast<Size>(page_monotonic());
    Size seen = latest.load();
    while (seen < now)
        if (latest.compare_exchange_weak(seen, now))
            return now;
    return seen;
}
Size port::wall() {
    return static_cast<Size>(page_wall());
}
Size port::granularity() {
    return static_cast<Size>(page_granularity());
}
void port::random(void* to, Size size) {
    page_random(to, static_cast<uint32_t>(size));
}
unsigned port::parallelism() {
    return page_parallelism();
}
// A page is not told how many of its processors are cores.
unsigned port::cores() {
    return 0;
}

void port::wait(std::uint32_t& word, std::uint32_t expected, Size nanoseconds) {
    const auto limit = nanoseconds > static_cast<Size>(std::numeric_limits<std::int64_t>::max())
                           ? std::int64_t{-1}
                           : static_cast<std::int64_t>(nanoseconds);
    __builtin_wasm_memory_atomic_wait32(reinterpret_cast<int*>(&word), static_cast<int>(expected),
                                        limit);
}
void port::wake(std::uint32_t& word, unsigned count) {
    __builtin_wasm_memory_atomic_notify(reinterpret_cast<int*>(&word), count);
}

// The browser decides who runs, and all workers are alike to it.
void port::hasten(unsigned) {}
void port::relax() {}
unsigned port::claims() {
    return 1;
}
void port::claim(unsigned) {}

Word port::enter(Size address, Word first, Word second, Size stack) {
    return page_enter(static_cast<uint32_t>(address), first, second, static_cast<uint32_t>(stack));
}
Size port::beneath(Size arguments) {
    return arguments;
}
void port::resume(Size call) {
    page_resume(static_cast<uint32_t>(call));
}
void port::deeper(unsigned slot, unsigned level) {
    page_helper(slot, level);
}
void port::leave() {
    page_leave();
}
bool port::start(unsigned slot) {
    page_start(slot);
    return true;
}
void port::output() {
    page_written();
}
void port::outside(unsigned passage) {
    page_outside(passage);
}
void port::secret(unsigned number) {
    page_secret(number);
}
void port::spawn(unsigned process) {
    page_spawn(process);
}
void port::copy(unsigned process) {
    page_copy(process);
}
void port::request(unsigned process) {
    page_request(process);
}
void port::count(unsigned process, Size address) {
    page_count(process, static_cast<uint32_t>(address));
}
void port::ended(unsigned process, int status, int terminated) {
    page_ended(process, status, terminated);
}

namespace {

// A file the store's worker has open.
class Kept final : public port::Medium {
public:
    Size size() override {
        return static_cast<Size>(page_store_size());
    }
    bool resize(Size size) override {
        return page_store_resize(static_cast<double>(size));
    }
    bool read(Size at, std::span<std::byte> to) override {
        return page_store_read(static_cast<double>(at), to.data(),
                               static_cast<uint32_t>(to.size()));
    }
    bool write(Size at, std::span<const std::byte> from) override {
        return page_store_write(static_cast<double>(at), from.data(),
                                static_cast<uint32_t>(from.size()));
    }
    bool flush() override {
        return page_store_flush();
    }
};

}  // namespace

port::Medium& port::medium() {
    static Kept kept;
    return kept;
}

}  // namespace okal

#endif
