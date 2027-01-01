// openkal.conn and openkal.datagram, between the programs of one page: at a name in a directory, at
// an address of the page's own loopback, or as a pair.
export module openkal.web:connections;
import std;
import :files;
import :object;
import :process;
import :stream;
import :types;
import :volume;

export namespace okweb {

// A handle on its way, with what it was.
struct Carriage {
    Handle kind;
    Ref<Object> object;
};

// One direction of a connection.
struct Flow : Object {
    static constexpr Size kStream = 262144;
    static constexpr Size kMessages = 4 << 20;  // what may wait of messages
    static constexpr Size kMessage = 1 << 20;   // what one may hold
    static constexpr std::size_t kHandles = 64;

    struct Letter {
        std::string bytes;
        std::vector<Carriage> handles;
    };
    Ring ring{kStream};  // a stream's bytes
    std::deque<std::pair<Size, std::vector<Carriage>>>
        beside;        // handles, by the byte they came with
    Size written = 0;  // bytes of the stream, ever
    Size taken = 0;
    std::deque<Letter> letters;  // messages
    Size waiting = 0;            // the bytes of those

    bool finished = false;  // nothing more is sent
    bool refused = false;   // nothing more is received
    Queue filled;
    Queue emptied;
};

// One end of a connection. It is a stream where its shape is one.
class Connection final : public Stream {
public:
    Connection(Size of, Ref<Flow> in, Ref<Flow> out)
        : shape(of), in_(std::move(in)), out_(std::move(out)) {}
    ~Connection() override;

    Word read(Guard& guard, Size to, Size size, Size until) override;
    Word write(Guard& guard, Size from, Size size, Size until) override;
    Connection* connection() override {
        return this;
    }
    Queue* readable() override {
        return &in_->filled;
    }
    Queue* writable() override {
        return &out_->emptied;
    }

    // A message of the program, by where it lies. The bytes that were sent, or the negated error.
    Word send(Guard& guard, Word message, Size until);
    // What was received, or the negated error; `count' is how many handles came.
    Word receive(Guard& guard, Word message, Size until, Size& count);
    int shutdown(int which);

    // The same for the page's end of a connection that leaves it: bytes of this module.
    std::size_t give(std::span<const std::byte> bytes);
    std::size_t take(std::span<std::byte> to);
    // The other end sends nothing more, and all of it was taken; it receives nothing more.
    bool drained() const {
        return in_->finished && !in_->ring.size();
    }
    bool unheard() const {
        return out_->refused;
    }

    const Size shape;
    std::optional<Address> peer;
    std::optional<Address> local;
private:
    bool messages() const {
        return shape & shape::message;
    }
    Ref<Flow> in_;
    Ref<Flow> out_;
};

class Listener final : public Object {
public:
    explicit Listener(Size of) : shape(of) {}
    ~Listener() override;
    const Size shape;
    Ref<Meeting> name;  // where it is found, by one of the two
    std::optional<Address> address;
    std::deque<Ref<Connection>> waiting;
    Queue arrived;
};

// A message with a boundary, and who sent it.
class Datagram final : public Object {
public:
    explicit Datagram(Address where) : address(where) {}
    ~Datagram() override;
    static constexpr std::size_t kWaiting = 256;
    struct Letter {
        std::string bytes;
        Address from;
    };
    Address address;
    std::deque<Letter> letters;
    Queue arrived;
    // What goes out of the page, by the number the page's worker knows this by.
    unsigned passage = 0;
};

// A way out of the page: a connection, or a datagram's. The page's worker carries what goes through
// it to where the network is and back; it is told whenever there is something to carry or to end.
class Passage final : public Object, public Watcher {
public:
    explicit Passage(unsigned of) : number(of) {}
    ~Passage() override;
    void stirred() override;

    const unsigned number;
    Address to{};
    // The page's end of the connection, until that is closed on both sides; what its opening came
    // to.
    Ref<Connection> end;
    std::optional<int> opened;
    Queue opened_queue;
    // A datagram's letters on their way out. The datagram is not held: it ends this as it goes.
    Datagram* datagram = nullptr;
    std::deque<Datagram::Letter> letters;
    bool over = false;
    bool told = false;  // and has not looked since
};

namespace connections {

// Where something is, or is to be.
struct At {
    int error = kOk;
    files::Name name{};
    std::optional<Address> address;
};
At place_of(Word place);
At address_of(Word address);
At name_of(files::Name name);

int pair(Guard& guard, Size shape, Word first, Word second);
int listen(Guard& guard, Size shape, At at, Word out);
int accept(Guard& guard, Word listener, Word out, Size until);
int open(Guard& guard, Size shape, const At& at, Word out, Size until);
int adopt(Guard& guard, Word stream, Size shape, Word out);
int send(Guard& guard, Word connection, Word message, Word sent);
int receive(Guard& guard, Word connection, Word message);
int shutdown(Guard& guard, Word connection, int which);
int endpoint(Guard& guard, Size kind, Word handle, int which, Word out);
int limits(Size shape, Word bytes, Word handles);
// The next connection there is, as a handle of the program; or null.
Ref<Connection> next(Listener& listener);

int open_datagram(Guard& guard, Word local, Word out);
int datagram_local(Guard& guard, Word datagram, Word out);
Word send_to(Guard& guard, Word datagram, Word from, Word size, Word to);
Word receive_from(Guard& guard, Word datagram, Word to, Word size, Word from, Size until);

// Whether the page has a way to the network.
void set_outside(bool there);
Passage* passage_of(unsigned number);
void end_passage(unsigned number);

}  // namespace connections

}  // namespace okweb
