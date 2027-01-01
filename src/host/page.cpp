// The host in a page: functions its worker gives this module as it is instantiated.
//
// An address of a program is passed as the 32 bits it has here; one with more is refused before.
module;
#if defined(__wasm__)
#include <stdint.h>
#endif

module openkal.web;
import std;
import :host;
import :types;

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

using okweb::Size;

constexpr Size kMemory = Size{1} << 32;

bool within(Size address, Size size) {
    return address < kMemory && size <= kMemory - address;
}

}  // namespace

namespace okweb {

bool host::read(void* to, Size from, Size size) {
    return within(from, size) &&
           page_read(to, static_cast<uint32_t>(from), static_cast<uint32_t>(size));
}
bool host::write(Size to, const void* from, Size size) {
    return within(to, size) &&
           page_write(static_cast<uint32_t>(to), from, static_cast<uint32_t>(size));
}
bool host::clear(Size to, Size size) {
    return within(to, size) && page_clear(static_cast<uint32_t>(to), static_cast<uint32_t>(size));
}
bool host::load(Size address, std::uint32_t& value) {
    return within(address, sizeof value) && page_load(static_cast<uint32_t>(address), &value);
}
bool host::reach(Size end) {
    return end <= kMemory && page_reach(static_cast<double>(end));
}

Size host::monotonic() {
    // The workers' clocks were set apart by microseconds: what one has read, no other is behind.
    static std::atomic<Size> latest{0};
    const Size now = static_cast<Size>(page_monotonic());
    Size seen = latest.load();
    while (seen < now)
        if (latest.compare_exchange_weak(seen, now))
            return now;
    return seen;
}
Size host::wall() {
    return static_cast<Size>(page_wall());
}
Size host::granularity() {
    return static_cast<Size>(page_granularity());
}
void host::random(void* to, Size size) {
    page_random(to, static_cast<uint32_t>(size));
}
unsigned host::parallelism() {
    return page_parallelism();
}
// A page is not told how many of its processors are cores.
unsigned host::cores() {
    return 0;
}

Word host::enter(Size address, Word first, Word second, Size stack) {
    return page_enter(static_cast<uint32_t>(address), first, second, static_cast<uint32_t>(stack));
}
void host::resume(Size call) {
    page_resume(static_cast<uint32_t>(call));
}
void host::deeper(unsigned slot, unsigned level) {
    page_helper(slot, level);
}
void host::leave() {
    page_leave();
}
void host::start(unsigned slot) {
    page_start(slot);
}
void host::output() {
    page_written();
}
void host::outside(unsigned passage) {
    page_outside(passage);
}
void host::secret(unsigned number) {
    page_secret(number);
}
void host::spawn(unsigned process) {
    page_spawn(process);
}
void host::copy(unsigned process) {
    page_copy(process);
}
void host::request(unsigned process) {
    page_request(process);
}
void host::count(unsigned process, Size address) {
    page_count(process, static_cast<uint32_t>(address));
}
void host::ended(unsigned process, int status, int terminated) {
    page_ended(process, status, terminated);
}

namespace {

// A file the store's worker has open.
class Kept final : public host::Medium {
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

host::Medium& host::medium() {
    static Kept kept;
    return kept;
}

}  // namespace okweb

#endif
