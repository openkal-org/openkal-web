module;
#if !defined(__wasm__)
#include <linux/futex.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

module openkal.web;
import std;
import :sync;
import :types;

namespace okweb {

#if defined(__wasm__)

void word::wait(std::uint32_t& word, std::uint32_t expected, Size nanoseconds) {
    const auto limit = nanoseconds > static_cast<Size>(std::numeric_limits<std::int64_t>::max())
                           ? std::int64_t{-1}
                           : static_cast<std::int64_t>(nanoseconds);
    __builtin_wasm_memory_atomic_wait32(reinterpret_cast<int*>(&word), static_cast<int>(expected),
                                        limit);
}

void word::wake(std::uint32_t& word, unsigned count) {
    __builtin_wasm_memory_atomic_notify(reinterpret_cast<int*>(&word), count);
}

#else

void word::wait(std::uint32_t& word, std::uint32_t expected, Size nanoseconds) {
    constexpr Size kSecond = 1'000'000'000;
    timespec limit{};
    const bool bounded = nanoseconds < Size{1} << 62;
    if (bounded) {
        limit.tv_sec = static_cast<time_t>(nanoseconds / kSecond);
        limit.tv_nsec = static_cast<long>(nanoseconds % kSecond);
    }
    ::syscall(SYS_futex, &word, FUTEX_WAIT_PRIVATE, expected, bounded ? &limit : nullptr, nullptr,
              0);
}

void word::wake(std::uint32_t& word, unsigned count) {
    ::syscall(SYS_futex, &word, FUTEX_WAKE_PRIVATE,
              static_cast<int>(std::min<unsigned>(count, std::numeric_limits<int>::max())), nullptr,
              nullptr, 0);
}

#endif

namespace {

thread_local bool t_has_it;

}  // namespace

bool Lock::is_mine() {
    return t_has_it;
}

void Lock::acquire(unsigned who, const std::function<void()>& meanwhile) {
    std::atomic_ref<std::uint32_t> held(word_);
    t_has_it = true;  // from here on, as whoever else asks is this worker itself
    std::uint32_t seen = 0;
    if (held.compare_exchange_strong(seen, who))
        return;
    // Whoever waited does not know who else does, so it says that somebody may.
    const std::uint32_t mine = who | kAwaited;
    constexpr Size kLookAgain = 20'000'000;
    for (;;) {
        seen = held.load();
        if (seen == 0 || retired_[seen & ~kAwaited].load()) {
            if (held.compare_exchange_strong(seen, mine))
                return;
            continue;
        }
        if ((seen & kAwaited) == 0 && !held.compare_exchange_strong(seen, seen | kAwaited))
            continue;
        if (meanwhile)
            meanwhile();
        word::wait(word_, seen | kAwaited, kLookAgain);
    }
}

void Lock::release(unsigned who) {
    std::atomic_ref<std::uint32_t> held(word_);
    t_has_it = false;
    std::uint32_t seen = held.load();
    while ((seen & ~kAwaited) == who) {
        if (!held.compare_exchange_strong(seen, 0))
            continue;
        if (seen & kAwaited)
            word::wake(word_, 1);
        return;
    }
}

}  // namespace okweb
