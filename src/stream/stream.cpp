module openkal.web;
import std;
import :host;
import :object;
import :process;
import :stream;
import :types;

namespace okweb {

// --- ring ----------------------------------------------------------------------------------------

void Ring::make_room(Size size) {
    if (size_ + size <= bytes_.size())
        return;
    std::vector<std::byte> larger(static_cast<std::size_t>(
        std::min(limit_, std::bit_ceil(std::max<Size>(size_ + size, 1024)))));
    for (Size index = 0; index < size_; ++index)
        larger[index] = bytes_[(first_ + index) % bytes_.size()];
    bytes_ = std::move(larger);
    first_ = 0;
}

void Ring::put(std::span<const std::byte> bytes) {
    bytes = bytes.first(static_cast<std::size_t>(std::min<Size>(bytes.size(), space())));
    if (bytes.empty())
        return;
    make_room(bytes.size());
    for (const std::byte byte : bytes)
        bytes_[(first_ + size_++) % bytes_.size()] = byte;
}

std::size_t Ring::take(std::span<std::byte> to) {
    const std::size_t size = static_cast<std::size_t>(std::min<Size>(to.size(), size_));
    for (std::size_t index = 0; index < size; ++index)
        to[index] = bytes_[(first_ + index) % bytes_.size()];
    size_ -= size;
    first_ = size_ ? (first_ + size) % bytes_.size() : 0;
    return size;
}

std::optional<Size> Ring::take_from(Size address, Size size) {
    size = std::min(size, space());
    if (!size)
        return 0;
    make_room(size);
    const Size at = (first_ + size_) % bytes_.size();
    const Size before_end = std::min<Size>(size, bytes_.size() - at);
    if (!host::read(bytes_.data() + at, address, before_end))
        return std::nullopt;
    if (size > before_end && !host::read(bytes_.data(), address + before_end, size - before_end))
        return std::nullopt;
    size_ += size;
    return size;
}

std::optional<Size> Ring::give_to(Size address, Size size) {
    size = std::min(size, size_);
    if (!size)
        return 0;
    const Size before_end = std::min<Size>(size, bytes_.size() - first_);
    if (!host::write(address, bytes_.data() + first_, before_end))
        return std::nullopt;
    if (size > before_end && !host::write(address + before_end, bytes_.data(), size - before_end))
        return std::nullopt;
    first_ = (first_ + size) % bytes_.size();
    size_ -= size;
    if (!size_)
        first_ = 0;
    return size;
}

// --- pipe ----------------------------------------------------------------------------------------

PipeEnd::PipeEnd(Ref<Pipe> pipe, bool writes) : pipe_(std::move(pipe)), writes_(writes) {
    ++(writes_ ? pipe_->writers : pipe_->readers);
}

PipeEnd::~PipeEnd() {
    if (--(writes_ ? pipe_->writers : pipe_->readers) == 0)
        (writes_ ? pipe_->filled : pipe_->emptied).wake_all();
}

Word PipeEnd::read(Guard& guard, Size to, Size size, Size until) {
    if (writes_)
        return -kInvalid;
    if (!size)
        return 0;
    const Ref<Pipe> pipe = pipe_;
    while (!pipe->ring.size()) {
        if (!pipe->writers)
            return 0;
        if (pipe->filled.wait(guard, until) != Waited::woken)
            return -kAgain;
    }
    const std::optional<Size> moved = pipe->ring.give_to(to, size);
    // Somebody else may want what is left.
    if (pipe->ring.size())
        pipe->filled.wake(1);
    if (!moved)
        return -kInvalid;
    pipe->emptied.wake_all();
    return static_cast<Word>(*moved);
}

Word PipeEnd::write(Guard& guard, Size from, Size size, Size until) {
    if (!writes_)
        return -kInvalid;
    const Ref<Pipe> pipe = pipe_;
    // What is not longer than this is not mixed with what others write.
    constexpr Size kTogether = 4096;
    const Size least = size <= kTogether ? size : 1;
    Size done = 0;
    while (done < size) {
        if (!pipe->readers)
            return done ? static_cast<Word>(done) : -kClosed;
        if (pipe->ring.space() < least) {
            if (pipe->emptied.wait(guard, until) != Waited::woken)
                return done ? static_cast<Word>(done) : -kAgain;
            continue;
        }
        const std::optional<Size> moved = pipe->ring.take_from(from + done, size - done);
        if (!moved)
            return done ? static_cast<Word>(done) : -kInvalid;
        done += *moved;
        pipe->filled.wake(1);
    }
    return static_cast<Word>(done);
}

// --- outlet --------------------------------------------------------------------------------------

namespace {

struct Written {
    unsigned outlet;
    std::vector<std::byte> bytes;
};

// What was written to all outlets and the page has not taken, in the order it was written in.
std::deque<Written>& written() {
    static auto* const all = new std::deque<Written>;
    return *all;
}

}  // namespace

std::size_t next_output(std::span<std::byte> to, unsigned& outlet) {
    std::deque<Written>& all = written();
    if (all.empty())
        return 0;
    std::vector<std::byte>& bytes = all.front().bytes;
    outlet = all.front().outlet;
    const std::size_t size = std::min(to.size(), bytes.size());
    std::copy_n(bytes.begin(), size, to.begin());
    if (size == bytes.size())
        all.pop_front();
    else
        bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size));
    return size;
}

void Outlet::put(std::span<const std::byte> bytes) {
    if (bytes.empty())
        return;
    on_the_way_ += bytes.size();
    std::deque<Written>& all = written();
    // One that the page was told of takes more until it is taken.
    constexpr std::size_t kSome = 65536;
    const bool is_first = all.empty();
    if (is_first || all.back().outlet != number_ || all.back().bytes.size() >= kSome)
        all.push_back({number_, {}});
    all.back().bytes.append_range(bytes);
    if (is_first)
        host::output();
}

void Outlet::send(std::span<const std::byte> bytes) {
    put(bytes);
}

void Outlet::taken(Size size) {
    on_the_way_ -= std::min(size, on_the_way_);
    if (on_the_way_ < kOnTheWay)
        room_.wake_all();
}

Word Outlet::write(Guard& guard, Size from, Size size, Size until) {
    std::array<std::byte, 8192> some;
    Size done = 0;
    while (done < size) {
        if (on_the_way_ >= kOnTheWay) {
            if (room_.wait(guard, until) != Waited::woken)
                return done ? static_cast<Word>(done) : -kAgain;
            continue;
        }
        const Size now = std::min<Size>(size - done, some.size());
        if (!host::read(some.data(), from + done, now))
            return done ? static_cast<Word>(done) : -kInvalid;
        send(std::span(some).first(static_cast<std::size_t>(now)));
        done += now;
    }
    return static_cast<Word>(done);
}

// --- terminal ------------------------------------------------------------------------------------

namespace {

constexpr char kInterrupt = 0x03;
constexpr char kEnd = 0x04;
constexpr char kErase = 0x7f;
constexpr char kBackspace = 0x08;
constexpr char kKill = 0x15;
constexpr char kEraseWord = 0x17;

std::span<const std::byte> bytes_of(std::string_view text) {
    return std::as_bytes(std::span(text));
}

// How far back the last character goes: UTF-8 is not cut within one.
std::size_t before_last(std::string_view text) {
    std::size_t at = text.size();
    while (at && (static_cast<unsigned char>(text[at - 1]) & 0xC0) == 0x80)
        --at;
    return at ? at - 1 : 0;
}

// How many cells a character takes; what is not one of the wide ranges takes one.
unsigned cells(std::string_view character) {
    const auto first = static_cast<unsigned char>(character.empty() ? 0 : character.front());
    char32_t point = first;
    if (first >= 0xF0)
        point = first & 0x07u;
    else if (first >= 0xE0)
        point = first & 0x0Fu;
    else if (first >= 0xC0)
        point = first & 0x1Fu;
    for (const char byte : character.substr(character.empty() ? 0 : 1))
        point = point << 6 | (static_cast<unsigned char>(byte) & 0x3Fu);
    const bool wide =
        (point >= 0x1100 && point <= 0x115F) || (point >= 0x2E80 && point <= 0xA4CF) ||
        (point >= 0xAC00 && point <= 0xD7A3) || (point >= 0xF900 && point <= 0xFAFF) ||
        (point >= 0xFE30 && point <= 0xFE6F) || (point >= 0xFF00 && point <= 0xFF60) ||
        (point >= 0xFFE0 && point <= 0xFFE6) || (point >= 0x1F300 && point <= 0x1F64F) ||
        (point >= 0x1F900 && point <= 0x1F9FF) || (point >= 0x20000 && point <= 0x3FFFD);
    return first < 0x20 ? 2 : wide ? 2 : 1;
}

}  // namespace

void Terminal::send(std::span<const std::byte> bytes) {
    if (mode_ & term::pass_output)
        return put(bytes);
    // A line feed moves down, and to the start of the line.
    std::string altered;
    for (const std::byte byte : bytes) {
        if (byte == std::byte{'\n'})
            altered += '\r';
        altered += static_cast<char>(byte);
    }
    put(bytes_of(altered));
}

void Terminal::echo(std::string_view text) {
    if (mode_ & term::echo)
        send(bytes_of(text));
}

void Terminal::finish_line() {
    input_.put(bytes_of(line_));
    stops_.push_back(taken_ + input_.size());
    line_.clear();
    typed_.wake_all();
}

void Terminal::key(char byte) {
    if (byte == '\r' && !(mode_ & term::pass_input))
        byte = '\n';
    if (byte == kInterrupt && !(mode_ & term::pass_control)) {
        echo("^C\n");
        line_.clear();
        interrupted();
        return;
    }
    if (!(mode_ & term::line_edit)) {
        input_.put(bytes_of(std::string_view(&byte, 1)));
        echo(std::string_view(&byte, 1));
        typed_.wake_all();
        return;
    }
    const auto erase = [&] {
        const std::size_t at = before_last(line_);
        for (unsigned cell = cells(std::string_view(line_).substr(at)); cell; --cell)
            echo("\b \b");
        line_.resize(at);
    };
    switch (byte) {
        case kErase:
        case kBackspace:
            if (!line_.empty())
                erase();
            return;
        case kKill:
            while (!line_.empty())
                erase();
            return;
        case kEraseWord:
            while (!line_.empty() && line_.back() == ' ')
                erase();
            while (!line_.empty() && line_.back() != ' ')
                erase();
            return;
        case kEnd:
            finish_line();
            return;
        case '\n':
            line_ += '\n';
            echo("\n");
            finish_line();
            return;
        default:
            if (line_.size() + 1 >= kTyped)
                return;
            line_ += byte;
            if (static_cast<unsigned char>(byte) < 0x20 && byte != '\t') {
                const char shown[2] = {'^', static_cast<char>(byte + 0x40)};
                echo(std::string_view(shown, 2));
            } else {
                echo(std::string_view(&byte, 1));
            }
    }
}

void Terminal::interrupted() {
    if (!foreground)
        return;
    each_process([unit = foreground](Process& process) {
        if (process.unit == unit)
            request_end(process, cause::interrupted);
    });
}

Word Inlet::read(Guard& guard, Size to, Size size, Size until) {
    if (!size)
        return 0;
    while (read_ == bytes_.size()) {
        if (closed_)
            return 0;
        if (filled_.wait(guard, until) != Waited::woken)
            return -kAgain;
    }
    const Size now = std::min<Size>(size, bytes_.size() - read_);
    if (!host::write(to, bytes_.data() + read_, now))
        return -kInvalid;
    read_ += static_cast<std::size_t>(now);
    if (read_ == bytes_.size()) {
        bytes_.clear();
        read_ = 0;
    }
    return static_cast<Word>(now);
}

void Inlet::given(std::span<const std::byte> bytes) {
    bytes_.append_range(bytes);
    filled_.wake_all();
}

void Inlet::closed() {
    closed_ = true;
    filled_.wake_all();
}

void Terminal::given(std::span<const std::byte> bytes) {
    for (const std::byte byte : bytes)
        key(static_cast<char>(byte));
}

void Terminal::resized(unsigned columns, unsigned rows) {
    columns_ = columns;
    rows_ = rows;
}

void Terminal::closed() {
    closed_ = true;
    typed_.wake_all();
}

void Terminal::set_mode(Size mode) {
    const Size next = (mode & kChanged) | term::sequences;
    // What was typed of a line belongs to whoever reads keys from now on.
    if ((mode_ & term::line_edit) && !(next & term::line_edit) && !line_.empty())
        finish_line();
    mode_ = next;
}

Word Terminal::read(Guard& guard, Size to, Size size, Size until) {
    if (!size)
        return 0;
    for (;;) {
        // A line at a time where lines are assembled.
        if (!(mode_ & term::line_edit))
            stops_.clear();
        const Size there = stops_.empty() ? input_.size() : stops_.front() - taken_;
        if (there || !stops_.empty()) {
            const std::optional<Size> moved =
                there ? input_.give_to(to, std::min(size, there)) : std::optional<Size>(0);
            if (!moved)
                return -kInvalid;
            taken_ += *moved;
            if (!stops_.empty() && stops_.front() == taken_)
                stops_.pop_front();
            return static_cast<Word>(*moved);
        }
        if (closed_)
            return 0;
        if (typed_.wait(guard, until) != Waited::woken)
            return -kAgain;
    }
}

}  // namespace okweb
