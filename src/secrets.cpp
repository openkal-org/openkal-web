module openkal.web;
import std;
import :guest;
import :host;
import :object;
import :process;
import :secrets;
import :types;

namespace okweb::secrets {

namespace {

constexpr Size kNameLimit = 255;
constexpr Size kSecretLimit = 1 << 20;
// A page that has not answered by then may be asking a person.
constexpr Size kPatience = 10'000'000'000;

struct Store final : Object {};

struct Request {
    Operation operation;
    std::string service;
    std::string account;
    std::string bytes;  // what is to be kept, or what was kept
    int error = -1;     // until it is answered
    Queue answered;

    ~Request() {
        wipe(bytes);
    }
};

struct Requests {
    bool there = false;
    unsigned next = 1;
    std::map<unsigned, Request> all;
};
Requests& requests() {
    static Requests* const one = new Requests;
    return *one;
}

// UTF-8 of 1 to 255 bytes with no control character in it.
bool is_name(std::string_view text) {
    constexpr std::uint32_t kLeast[] = {0, 0x80, 0x800, 0x10000};
    if (text.empty())
        return false;
    for (std::size_t at = 0; at < text.size();) {
        const auto first = static_cast<std::uint8_t>(text[at++]);
        if (first < 0x20 || first == 0x7f)
            return false;
        if (first < 0x80)
            continue;
        const int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
        if (first < 0xc2 || first > 0xf4 || at + more > text.size())
            return false;
        std::uint32_t code = first & (0x3f >> more);
        for (int index = 0; index < more; ++index) {
            const auto next = static_cast<std::uint8_t>(text[at++]);
            if ((next & 0xc0) != 0x80)
                return false;
            code = code << 6 | (next & 0x3f);
        }
        if (code < kLeast[more] || code > 0x10ffff || (code >= 0xd800 && code < 0xe000))
            return false;
    }
    return true;
}

struct Answer {
    int error;
    std::string bytes;
};

// The bytes, where there are any, are taken over, and wiped with the request.
Answer ask(Guard& guard, Word store, Operation operation, const Name& name,
           std::string bytes = {}) {
    std::optional<std::string> service = guest::text(name.service, name.service_length, kNameLimit);
    std::optional<std::string> account = guest::text(name.account, name.account_length, kNameLimit);
    if (!guard.process().handles.find(Handle::secret, store) || !service || !account ||
        !is_name(*service) || !is_name(*account)) {
        wipe(bytes);
        return {kInvalid, {}};
    }
    Requests& own = requests();
    const unsigned number = own.next++;
    Request& request = own.all[number];
    request.operation = operation;
    request.service = std::move(*service);
    request.account = std::move(*account);
    request.bytes = std::move(bytes);
    host::secret(number);
    const Size until = deadline(kPatience);
    while (request.error < 0 && request.answered.wait(guard, until) == Waited::woken) {}
    Answer answer{request.error < 0 ? kAgain : request.error, {}};
    if (operation == Operation::get && !answer.error)
        answer.bytes = std::move(request.bytes);
    own.all.erase(number);
    return answer;
}

}  // namespace

void wipe(std::span<char> bytes) {
    // What is not read again would not have to be written, were it not volatile.
    for (volatile char& each : bytes)
        each = 0;
}

int open(Guard& guard, Word out) {
    if (!out)
        return kInvalid;
    if (!requests().there)
        return kNotFound;
    const Word store = guard.process().handles.add(Handle::secret, made<Store>());
    if (guest::give(out, store))
        return kOk;
    guard.process().handles.remove(Handle::secret, store);
    return kInvalid;
}

int put(Guard& guard, Word store, const Name& name, Word secret, Word length) {
    if (as_size(length) > kSecretLimit)
        return kNoSpace;
    std::string bytes(static_cast<std::size_t>(as_size(length)), '\0');
    if (!bytes.empty() && !host::read(bytes.data(), as_size(secret), bytes.size()))
        return kInvalid;
    return ask(guard, store, Operation::put, name, std::move(bytes)).error;
}

Word get(Guard& guard, Word store, const Name& name, Word out, Word room) {
    Answer answer = ask(guard, store, Operation::get, name);
    if (answer.error)
        return -answer.error;
    const Word length = guest::copy(answer.bytes, out, room);
    wipe(answer.bytes);
    return length;
}

int remove(Guard& guard, Word store, const Name& name) {
    return ask(guard, store, Operation::remove, name).error;
}

void set_there(bool there) {
    requests().there = there;
}

std::string asked(unsigned number) {
    const auto found = requests().all.find(number);
    if (found == requests().all.end())
        return {};
    const Request& request = found->second;
    std::string all;
    // In one piece from the start, so that no shorter one is left behind.
    all.reserve(3 + request.service.size() + request.account.size() + request.bytes.size());
    all += static_cast<char>(request.operation);
    all += static_cast<char>(request.service.size());
    all += request.service;
    all += static_cast<char>(request.account.size());
    all += request.account;
    all += request.bytes;
    return all;
}

void answer(unsigned number, int error, std::span<char> bytes) {
    const auto found = requests().all.find(number);
    if (found != requests().all.end() && found->second.error < 0) {
        Request& request = found->second;
        wipe(request.bytes);
        request.bytes.assign(bytes.data(), bytes.size());
        request.error = error;
        request.answered.wake_all();
    }
    wipe(bytes);
}

}  // namespace okweb::secrets
