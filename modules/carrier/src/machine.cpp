module openkal.web.carrier;
import std;
import :machine;
import :socket;
import :wire;

namespace okweb::carrier {

namespace {

enum Kind : std::uint8_t {
    kStart = 1,
    kBytes,
    kSize,
    kOver,  // or end, from here
    kTaken,
    kSecret,
    kHello,
    kNoted,
};
enum Operation : std::uint8_t { kGet, kPut, kRemove };

std::string size_text(Machine::Size size) {
    std::string bytes;
    for (const std::uint16_t value : {size.columns, size.rows}) {
        bytes += static_cast<char>(value);
        bytes += static_cast<char>(value >> 8);
    }
    return bytes;
}

std::string count_text(std::uint64_t value) {
    return wire::number(static_cast<std::uint32_t>(value)) +
           wire::number(static_cast<std::uint32_t>(value >> 32));
}

}  // namespace

struct Machine::State {
    struct Open {
        Shown shown;
        std::uint64_t came = 0;
        std::uint64_t taken = 0;
        bool is_said = false;  // the page was told of it
    };

    std::mutex mutex;
    Secrets secrets;
    std::function<void(std::string_view)> noted;
    std::function<void()> stirred;
    std::map<Terminal, Open> open;
    Terminal next = 1;
    unsigned page = 0;      // the connection there is, or 0
    unsigned pages = 0;     // that there were
    bool is_there = false;  // the page said hello
    std::vector<std::string> out;

    // Under the lock; what is said waits for a page.
    void say(std::uint8_t kind, std::uint32_t number,
             std::initializer_list<std::string_view> rest) {
        out.push_back(wire::written(static_cast<wire::Kind>(kind), number, rest));
        if (stirred && is_there)
            stirred();
    }

    // None is there. What was said to one of what it has may not have come, and is said anew.
    void leave() {
        page = 0;
        is_there = false;
        std::erase_if(out, [](const std::string& message) {
            return message[0] == static_cast<char>(kTaken) ||
                   message[0] == static_cast<char>(kSecret);
        });
    }

    // A page is there, with the terminals it has.
    std::vector<Shown> met(const std::set<Terminal>& there) {
        std::vector<Shown> gone;
        std::vector<std::string> waited = std::exchange(out, {});
        is_there = true;
        for (const Terminal terminal : there)
            if (const auto found = open.find(terminal); found == open.end())
                say(kOver, terminal, {});
            else
                say(kTaken, terminal, {count_text(found->second.taken = found->second.came)});
        std::erase_if(open, [&](auto& each) {
            auto& [terminal, one] = each;
            if (!one.is_said || there.contains(terminal))
                return false;
            gone.push_back(std::move(one.shown));
            return true;
        });
        std::ranges::move(waited, std::back_inserter(out));
        if (stirred)
            stirred();
        return gone;
    }
};

Machine::Machine(Secrets secrets, std::function<void(std::string_view)> noted)
    : state_(std::make_unique<State>()) {
    state_->secrets = std::move(secrets);
    state_->noted = std::move(noted);
}
Machine::~Machine() = default;

Machine::Terminal Machine::start(const Program& program, Size size, Shown shown) {
    State& own = *state_;
    std::string asked = wire::text(program.path) + wire::text(program.directory);
    asked += wire::number(static_cast<std::uint32_t>(program.arguments.size()));
    for (const std::string& argument : program.arguments)
        asked += wire::text(argument);
    asked += wire::number(static_cast<std::uint32_t>(program.variables.size()));
    for (const auto& [name, value] : program.variables)
        asked += wire::text(name + "=" + value);
    const std::scoped_lock lock(own.mutex);
    const Terminal terminal = own.next++;
    own.open.emplace(terminal, State::Open{.shown = std::move(shown)});
    own.say(kStart, terminal, {asked, size_text(size)});
    return terminal;
}

void Machine::type(Terminal terminal, std::string_view keys) {
    const std::scoped_lock lock(state_->mutex);
    if (state_->open.contains(terminal))
        state_->say(kBytes, terminal, {keys});
}

void Machine::resize(Terminal terminal, Size size) {
    const std::scoped_lock lock(state_->mutex);
    if (state_->open.contains(terminal))
        state_->say(kSize, terminal, {size_text(size)});
}

void Machine::took(Terminal terminal, std::size_t bytes) {
    const std::scoped_lock lock(state_->mutex);
    const auto found = state_->open.find(terminal);
    if (found == state_->open.end())
        return;
    // What came before the connection broke was said to be taken as a page came again.
    State::Open& one = found->second;
    const std::uint64_t taken = std::min(one.came, one.taken + bytes);
    if (std::exchange(one.taken, taken) != taken && state_->is_there)
        state_->say(kTaken, terminal, {count_text(taken)});
}

void Machine::end(Terminal terminal) {
    const std::scoped_lock lock(state_->mutex);
    if (state_->open.contains(terminal))
        state_->say(kOver, terminal, {});
}

void Machine::serve(std::function<void()> stirred) {
    const std::scoped_lock lock(state_->mutex);
    state_->stirred = std::move(stirred);
}

unsigned Machine::connected() {
    const std::scoped_lock lock(state_->mutex);
    state_->leave();
    return state_->page = ++state_->pages;
}

void Machine::lost(unsigned page) {
    const std::scoped_lock lock(state_->mutex);
    if (state_->page == page)
        state_->leave();
}

bool Machine::has(unsigned page) const {
    const std::scoped_lock lock(state_->mutex);
    return state_->page == page;
}

std::vector<std::string> Machine::said() {
    const std::scoped_lock lock(state_->mutex);
    if (!state_->is_there)
        return {};
    for (auto& [terminal, one] : state_->open)
        one.is_said = true;
    return std::exchange(state_->out, {});
}

bool Machine::heard(std::string_view message) {
    State& own = *state_;
    if (message.size() < wire::kHead)
        return false;
    const std::uint32_t number = *wire::read_number(message.substr(1));
    std::string_view rest = message.substr(wire::kHead);
    switch (static_cast<std::uint8_t>(message[0])) {
        case kHello:
            {
                std::set<Terminal> there;
                for (; rest.size() >= 4; rest.remove_prefix(4))
                    there.insert(*wire::read_number(rest));
                std::vector<Shown> gone;
                {
                    const std::scoped_lock lock(own.mutex);
                    gone = own.met(there);
                }
                for (const Shown& shown : gone)
                    if (shown.over)
                        shown.over({.how = End::How::by_another, .why = "the page began anew"});
                return rest.empty();
            }
        case kBytes:
            {
                std::function<void(std::string_view)> bytes;
                {
                    const std::scoped_lock lock(own.mutex);
                    const auto found = own.open.find(number);
                    if (found == own.open.end())
                        return true;
                    found->second.came += rest.size();
                    bytes = found->second.shown.bytes;
                }
                if (bytes)
                    bytes(rest);
                else
                    took(number, rest.size());
                return true;
            }
        case kOver:
            {
                if (rest.empty())
                    return false;
                End end{.how = static_cast<End::How>(rest[0])};
                const std::optional<std::uint32_t> status = wire::read_number(rest.substr(1));
                if (end.how > End::How::not_begun || !status)
                    return false;
                end.status = static_cast<int>(*status);
                rest.remove_prefix(5);
                std::optional<std::string_view> why = wire::take_text(rest);
                if (!why)
                    return false;
                end.why = *why;
                Shown shown;
                {
                    const std::scoped_lock lock(own.mutex);
                    const auto found = own.open.find(number);
                    if (found == own.open.end())
                        return true;
                    shown = std::move(found->second.shown);
                    own.open.erase(found);
                }
                if (shown.over)
                    shown.over(end);
                return true;
            }
        case kSecret:
            {
                if (rest.empty())
                    return false;
                const auto operation = static_cast<std::uint8_t>(rest[0]);
                rest.remove_prefix(1);
                const std::optional<std::string_view> service = wire::take_text(rest);
                const std::optional<std::string_view> account = wire::take_text(rest);
                if (operation > kRemove || !service || !account)
                    return false;
                std::string secret;
                int error = error::kNotSupported;
                if (operation == kGet && own.secrets.get) {
                    if (auto found = own.secrets.get(*service, *account)) {
                        error = 0;
                        secret = std::move(*found);
                    } else {
                        error = found.error();
                    }
                } else if (operation == kPut && own.secrets.put) {
                    error = own.secrets.put(*service, *account, rest);
                } else if (operation == kRemove && own.secrets.remove) {
                    error = own.secrets.remove(*service, *account);
                }
                const char answer = static_cast<char>(error);
                const std::scoped_lock lock(own.mutex);
                own.say(kSecret, number, {std::string_view(&answer, 1), secret});
                return true;
            }
        case kNoted:
            {
                const std::optional<std::string_view> text = wire::take_text(rest);
                if (text && own.noted)
                    own.noted(*text);
                return text.has_value();
            }
        default:
            return false;
    }
}

}  // namespace okweb::carrier
