// What bytes go through: the ends of a pipe, a terminal, whatever the page put there, an open file.
export module openkal.web:stream;
import std;
import :object;
import :process;
import :types;

export namespace okweb {

class Stream : public Object {
public:
    // A count, or the negated error. Zero of `read' is the end. `until' is of the monotonic clock.
    virtual Word read(Guard& guard, Size to, Size size, Size until) = 0;
    virtual Word write(Guard& guard, Size from, Size size, Size until) = 0;
    virtual int flush(Guard&) {
        return kOk;
    }
    virtual class Terminal* terminal() {
        return nullptr;
    }
    virtual class OpenFile* open_file() {
        return nullptr;
    }
    virtual class Connection* connection() {
        return nullptr;
    }

    // What is woken when a read, or a write, that could not be carried out may be. Null where none
    // ever waits.
    virtual Queue* readable() {
        return nullptr;
    }
    virtual Queue* writable() {
        return nullptr;
    }
};

// Bytes in order, in a ring that is as large as it was ever needed and no larger than its limit.
class Ring {
public:
    explicit Ring(Size limit) : limit_(limit) {}
    Size size() const {
        return size_;
    }
    Size space() const {
        return limit_ - size_;
    }
    void put(std::span<const std::byte> bytes);
    std::size_t take(std::span<std::byte> to);
    // From the program and to it; how many it was, and nothing where its memory does not take them.
    std::optional<Size> take_from(Size address, Size size);
    std::optional<Size> give_to(Size address, Size size);
private:
    void make_room(Size size);
    std::vector<std::byte> bytes_;
    Size first_ = 0;
    Size size_ = 0;
    Size limit_;
};

// A pipe is there for as long as one of its ends is.
struct Pipe : Object {
    static constexpr Size kRoom = 65536;
    Ring ring{kRoom};
    unsigned readers = 0;
    unsigned writers = 0;
    Queue filled;
    Queue emptied;
};

class PipeEnd final : public Stream {
public:
    PipeEnd(Ref<Pipe> pipe, bool writes);
    ~PipeEnd() override;
    Word read(Guard& guard, Size to, Size size, Size until) override;
    Word write(Guard& guard, Size from, Size size, Size until) override;
    Queue* readable() override {
        return &pipe_->filled;
    }
    Queue* writable() override {
        return &pipe_->emptied;
    }
private:
    Ref<Pipe> pipe_;
    bool writes_;
};

// Reads the end, and takes whatever is written.
class Nothing final : public Stream {
public:
    Word read(Guard&, Size, Size, Size) override {
        return 0;
    }
    Word write(Guard&, Size, Size size, Size) override {
        return static_cast<Word>(size);
    }
};

// Where a stream ends in the page: what is written goes to an outlet, and nothing is read.
class Outlet : public Stream {
public:
    explicit Outlet(unsigned number) : number_(number) {}
    Word read(Guard&, Size, Size, Size) override {
        return 0;
    }
    Word write(Guard& guard, Size from, Size size, Size until) override;
    Queue* writable() override {
        return &room_;
    }
    unsigned number() const {
        return number_;
    }
    // The page has dealt with so many of the bytes it was given.
    void taken(Size size);
    // What the page has for whoever reads here, and that it has no more.
    virtual void given(std::span<const std::byte>) {}
    virtual void closed() {}
protected:
    // Bytes on their way: a program that writes faster than the page takes waits here.
    static constexpr Size kOnTheWay = 262144;
    virtual void send(std::span<const std::byte> bytes);
    void put(std::span<const std::byte> bytes);
private:
    unsigned number_;
    Size on_the_way_ = 0;
    Queue room_;
};

// The next of what was written to any outlet: how much of it was put there, and which one it is
// for. Nothing is left where it is zero; the page is told again once something is there.
std::size_t next_output(std::span<std::byte> to, unsigned& outlet);

// A program's input from the page. The page is not held back: what it gives and nobody read yet is
// kept.
class Inlet final : public Outlet {
public:
    explicit Inlet(unsigned number) : Outlet(number) {}
    Word read(Guard& guard, Size to, Size size, Size until) override;
    Queue* readable() override {
        return &filled_;
    }
    void given(std::span<const std::byte> bytes) override;
    void closed() override;
private:
    std::vector<std::byte> bytes_;
    std::size_t read_ = 0;
    bool closed_ = false;
    Queue filled_;
};

// A screen and a keyboard of the page.
class Terminal final : public Outlet {
public:
    Terminal(unsigned number, unsigned columns, unsigned rows)
        : Outlet(number), columns_(columns), rows_(rows) {}
    Word read(Guard& guard, Size to, Size size, Size until) override;
    Terminal* terminal() override {
        return this;
    }

    Queue* readable() override {
        return &typed_;
    }

    // What the page says of it.
    void given(std::span<const std::byte> bytes) override;
    void resized(unsigned columns, unsigned rows);
    void closed() override;

    Size mode() const {
        return mode_;
    }
    void set_mode(Size mode);
    // The unit whose keyboard it is: an interruption asks its programs to end.
    Ref<Unit> foreground;
    unsigned columns() const {
        return columns_;
    }
    unsigned rows() const {
        return rows_;
    }
protected:
    void send(std::span<const std::byte> bytes) override;
private:
    void echo(std::string_view text);
    void key(char byte);
    // The interruption was typed, and no program asked to have it for itself.
    void interrupted();
    void finish_line();
    static constexpr Size kSettled = term::line_edit | term::echo | term::sequences;
    static constexpr Size kChanged =
        term::line_edit | term::echo | term::pass_control | term::pass_input | term::pass_output;
    static constexpr Size kTyped = 65536;
    Size mode_ = kSettled;
    unsigned columns_;
    unsigned rows_;
    std::string line_;  // what is typed and not yet given on, as lines are assembled
    Ring input_{kTyped};
    Size taken_ = 0;  // of what was typed, by programs
    // Where a read stops at most, counted as that is: behind each line, and at an end that was
    // typed, which is a line of nothing.
    std::deque<Size> stops_;
    bool closed_ = false;
    Queue typed_;
};

}  // namespace okweb
