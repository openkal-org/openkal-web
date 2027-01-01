module openkal.web;
import std;
import :connections;
import :files;
import :guest;
import :host;
import :object;
import :process;
import :stream;
import :types;
import :volume;

namespace okweb {

namespace {

// --- the page's own loopback ---------------------------------------------------------------------

using Port = std::uint32_t;

struct Loopback {
    std::map<Port, Listener*> listeners;
    std::map<Port, Datagram*> datagrams;
    Port next = 49152;

    // A port nobody has, of those that are given out.
    template <class Table>
    Port free(const Table& table) {
        constexpr Port kFirst = 49152;
        constexpr Port kLast = 65535;
        for (Port tried = kFirst; tried <= kLast; ++tried) {
            const Port port = next;
            next = next == kLast ? kFirst : next + 1;
            if (!table.contains(port))
                return port;
        }
        return 0;
    }
};

Loopback& loopback() {
    static Loopback* const one = new Loopback;
    return *one;
}

struct Way {
    bool there = false;
    std::map<unsigned, Ref<Passage>> passages;
    unsigned next = 1;
};

Way& outside() {
    static Way* const one = new Way;
    return *one;
}

Ref<Passage> new_passage(const Address& to) {
    const Ref<Passage> passage = made<Passage>(outside().next++);
    passage->to = to;
    outside().passages.emplace(passage->number, passage);
    return passage;
}

enum class Reach { nowhere, unspecified, loopback, elsewhere };

Reach reach_of(const Address& address) {
    const std::span<const std::uint8_t> bytes(address.bytes,
                                              std::min<std::size_t>(address.length, 16));
    const bool empty = std::ranges::all_of(bytes, [](std::uint8_t byte) { return byte == 0; });
    if (address.length == 4)
        return empty ? Reach::unspecified : bytes[0] == 127 ? Reach::loopback : Reach::elsewhere;
    if (address.length != 16 && address.length != 20)
        return Reach::nowhere;
    if (empty)
        return Reach::unspecified;
    const bool one = bytes[15] == 1 && std::ranges::all_of(bytes.first(15), [](std::uint8_t byte) {
                         return byte == 0;
                     });
    return one ? Reach::loopback : Reach::elsewhere;
}

// The loopback address of the kind another one is, with a port.
Address own_address(const Address& like, Port port) {
    Address address{};
    address.length = like.length == 4 ? 4 : 16;
    if (address.length == 4) {
        address.bytes[0] = 127;
        address.bytes[3] = 1;
    } else {
        address.bytes[15] = 1;
    }
    address.port = port;
    return address;
}

// --- where a connection reaches ------------------------------------------------------------------

bool known(Size shape) {
    return (shape & ~(shape::message | shape::handles)) == 0;
}

struct Pair {
    Ref<Connection> first;
    Ref<Connection> second;
};

Pair new_pair(Size shape) {
    const Ref<Flow> there = made<Flow>();
    const Ref<Flow> back = made<Flow>();
    return {made<Connection>(shape, back, there), made<Connection>(shape, there, back)};
}

Connection* connection_of(Guard& guard, Word number) {
    return guard.process().handles.find<Connection>(Handle::connection, number);
}

// --- handles that are carried --------------------------------------------------------------------

struct Carrying {
    int error = kOk;
    std::vector<Carriage> all;
};

Carrying carried(Guard& guard, const Message& message, bool in_a_message) {
    if (message.count > Flow::kHandles)
        return {kInvalid};
    const Handles& own = guard.process().handles;
    Carrying carrying;
    for (Size index = 0; index < message.count; ++index) {
        const auto each =
            guest::take<Carried>(static_cast<Word>(message.handles + index * sizeof(Carried)));
        if (!each || each->kind > static_cast<Size>(Handle::event))
            return {kInvalid};
        const Handle kind = static_cast<Handle>(each->kind);
        const Word number = static_cast<Word>(each->handle);
        Object* object = nullptr;
        switch (kind) {
            case Handle::stream:
                // A program's own streams, and the stream of whatever has one.
                for (const Handle of :
                     {Handle::stream, Handle::file, Handle::owned_stream, Handle::connection})
                    if (!object)
                        object = own.find(of, number);
                break;
            case Handle::owned_stream:
            case Handle::file:
            case Handle::directory:
                object = own.find(kind, number);
                break;
            case Handle::connection:
                object = own.find(kind, number);
                if (object &&
                    (!in_a_message || !(static_cast<Connection*>(object)->shape & shape::message)))
                    return {kInvalid};
                break;
            case Handle::job:
                return {kNotSupported};
            default:
                return {kInvalid};
        }
        if (!object)
            return {kInvalid};
        if (kind == Handle::directory) {
            const auto& directory = static_cast<const OpenDirectory&>(*object);
            // Beside a stream's bytes no rights travel.
            if (!in_a_message && directory.rights())
                return {kNotSupported};
            carrying.all.push_back({kind, directory.copy()});
        } else {
            carrying.all.push_back({kind, Ref(object)});
        }
    }
    return carrying;
}

// Gives the program handles of its own to what was carried, and says which.
bool hand_over(Guard& guard, std::vector<Carriage>& handles, Size to, bool in_a_message) {
    Handles& own = guard.process().handles;
    for (std::size_t index = 0; index < handles.size(); ++index) {
        Handle kind = handles[index].kind;
        if (kind == Handle::stream)
            kind = Handle::owned_stream;
        // The environment's convention has no kinds: what is read and written arrives as a file.
        if (!in_a_message && kind == Handle::owned_stream)
            kind = Handle::file;
        const Carried told{static_cast<Size>(kind),
                           as_size(own.add(kind, std::move(handles[index].object)))};
        if (!guest::give(static_cast<Word>(to + index * sizeof(Carried)), told))
            return false;
    }
    return true;
}

}  // namespace

// --- a connection --------------------------------------------------------------------------------

Connection::~Connection() {
    out_->finished = true;
    out_->filled.wake_all();
    in_->refused = true;
    in_->letters.clear();
    in_->emptied.wake_all();
}

Word Connection::read(Guard& guard, Size to, Size size, Size until) {
    if (messages())
        return -kInvalid;
    if (!size)
        return 0;
    const Ref<Flow> in = in_;
    while (!in->ring.size()) {
        if (in->finished || in->refused)
            return 0;
        if (in->filled.wait(guard, until) != Waited::woken)
            return -kAgain;
    }
    const std::optional<Size> moved = in->ring.give_to(to, size);
    if (in->ring.size())
        in->filled.wake(1);
    if (!moved)
        return -kInvalid;
    in->taken += *moved;
    // Handles that came with bytes read as a stream alone are let go.
    while (!in->beside.empty() && in->beside.front().first < in->taken)
        in->beside.pop_front();
    in->emptied.wake_all();
    return static_cast<Word>(*moved);
}

Word Connection::write(Guard& guard, Size from, Size size, Size until) {
    if (messages())
        return -kInvalid;
    const Ref<Flow> out = out_;
    Size done = 0;
    while (done < size) {
        if (out->refused || out->finished)
            return done ? static_cast<Word>(done) : -kClosed;
        if (!out->ring.space()) {
            if (out->emptied.wait(guard, until) != Waited::woken)
                return done ? static_cast<Word>(done) : -kAgain;
            continue;
        }
        const std::optional<Size> moved = out->ring.take_from(from + done, size - done);
        if (!moved)
            return done ? static_cast<Word>(done) : -kInvalid;
        done += *moved;
        out->written += *moved;
        out->filled.wake(1);
    }
    return static_cast<Word>(done);
}

Word Connection::send(Guard& guard, Word at, Size until) {
    const std::optional<Message> message = guest::take<Message>(at);
    if (!message || message->size < sizeof(Message))
        return -kInvalid;
    if (message->count && !(shape & shape::handles))
        return -kInvalid;
    const Ref<Flow> out = out_;
    if (!messages()) {
        if (!message->length)
            return message->count ? -kInvalid : 0;
        Carrying carrying = carried(guard, *message, false);
        if (carrying.error)
            return -carrying.error;
        while (!out->ring.space() && !out->refused && !out->finished)
            if (out->emptied.wait(guard, until) != Waited::woken)
                return -kAgain;
        if (out->refused || out->finished)
            return -kClosed;
        const Size first = out->written;
        const std::optional<Size> moved = out->ring.take_from(message->bytes, message->length);
        if (!moved)
            return -kInvalid;
        out->written += *moved;
        if (!carrying.all.empty())
            out->beside.emplace_back(first, std::move(carrying.all));
        out->filled.wake(1);
        return static_cast<Word>(*moved);
    }
    if (message->length > Flow::kMessage)
        return -kInvalid;
    Carrying carrying = carried(guard, *message, true);
    if (carrying.error)
        return -carrying.error;
    std::optional<std::string> bytes =
        guest::text(static_cast<Word>(message->bytes), static_cast<Word>(message->length),
                    Flow::kMessage);
    if (!bytes)
        return -kInvalid;
    while (out->waiting + message->length > Flow::kMessages && !out->refused && !out->finished)
        if (out->emptied.wait(guard, until) != Waited::woken)
            return -kAgain;
    if (out->refused || out->finished)
        return -kClosed;
    out->waiting += message->length;
    out->letters.push_back({std::move(*bytes), std::move(carrying.all)});
    out->filled.wake(1);
    return static_cast<Word>(message->length);
}

Word Connection::receive(Guard& guard, Word at, Size until, Size& count) {
    count = 0;
    const std::optional<Message> room = guest::take<Message>(at);
    if (!room || room->size < sizeof(Message))
        return -kInvalid;
    const auto tell = [&](Size length, Size handles) {
        Message told = *room;
        told.length = length;
        told.count = handles;
        return guest::give(at, told);
    };
    const Ref<Flow> in = in_;
    if (!messages()) {
        if (room->count && room->count < Flow::kHandles)
            return -kInvalid;
        while (!in->ring.size() && !in->finished && !in->refused)
            if (in->filled.wait(guard, until) != Waited::woken)
                return -kAgain;
        // The bytes up to the next handles, or those that came with the ones that are taken now.
        std::vector<Carriage> handles;
        Size size = std::min(room->length, in->ring.size());
        if (!in->beside.empty() && size) {
            if (in->beside.front().first == in->taken) {
                handles = std::move(in->beside.front().second);
                in->beside.pop_front();
            }
            if (!in->beside.empty())
                size = std::min(size, in->beside.front().first - in->taken);
        }
        const std::optional<Size> moved = in->ring.give_to(room->bytes, size);
        if (in->ring.size())
            in->filled.wake(1);
        if (!moved)
            return -kInvalid;
        in->taken += *moved;
        in->emptied.wake_all();
        if (!room->count)
            handles.clear();
        count = handles.size();
        if (!hand_over(guard, handles, room->handles, false) || !tell(*moved, count))
            return -kInvalid;
        return static_cast<Word>(*moved);
    }
    while (in->letters.empty()) {
        if (in->refused)
            return 0;
        if (in->finished)
            return -kClosed;
        if (in->filled.wait(guard, until) != Waited::woken)
            return -kAgain;
    }
    Flow::Letter& next = in->letters.front();
    count = next.handles.size();
    if (next.bytes.size() > room->length || next.handles.size() > room->count) {
        const Size handles = std::exchange(count, 0);
        return tell(next.bytes.size(), handles) ? -kNoSpace : -kInvalid;
    }
    if (!next.bytes.empty() && !host::write(room->bytes, next.bytes.data(), next.bytes.size()))
        return -kInvalid;
    Flow::Letter letter = std::move(next);
    in->letters.pop_front();
    in->waiting -= letter.bytes.size();
    in->emptied.wake_all();
    if (!in->letters.empty())
        in->filled.wake(1);
    if (!hand_over(guard, letter.handles, room->handles, true) || !tell(letter.bytes.size(), count))
        return -kInvalid;
    return static_cast<Word>(letter.bytes.size());
}

std::size_t Connection::give(std::span<const std::byte> bytes) {
    if (out_->refused || out_->finished)
        return bytes.size();
    const std::size_t taken =
        static_cast<std::size_t>(std::min<Size>(bytes.size(), out_->ring.space()));
    out_->ring.put(bytes.first(taken));
    out_->written += taken;
    out_->filled.wake_all();
    return taken;
}

std::size_t Connection::take(std::span<std::byte> to) {
    const std::size_t moved = in_->ring.take(to);
    in_->taken += moved;
    if (moved)
        in_->emptied.wake_all();
    return moved;
}

int Connection::shutdown(int which) {
    if (which < direction::read || which > (direction::read | direction::write))
        return kInvalid;
    if (which & direction::read) {
        in_->refused = true;
        in_->filled.wake_all();
        in_->emptied.wake_all();
    }
    if (which & direction::write) {
        out_->finished = true;
        out_->filled.wake_all();
        out_->emptied.wake_all();
    }
    return kOk;
}

Listener::~Listener() {
    if (name && name->listener == this)
        name->listener = nullptr;
    if (address)
        loopback().listeners.erase(address->port);
}

Datagram::~Datagram() {
    loopback().datagrams.erase(address.port);
    if (Passage* const out = connections::passage_of(passage)) {
        out->datagram = nullptr;
        out->over = true;
        out->stirred();
    }
}

Passage::~Passage() {
    if (end) {
        end->readable()->leave(*this);
        end->writable()->leave(*this);
    }
}

void Passage::stirred() {
    if (!std::exchange(told, true))
        host::outside(number);
}

// --- the operations ------------------------------------------------------------------------------

namespace connections {

At address_of(Word given) {
    const std::optional<Address> address = guest::take<Address>(given);
    if (!address || reach_of(*address) == Reach::nowhere || address->port > 65535)
        return {kInvalid};
    return {.address = address};
}

At name_of(files::Name name) {
    return {.name = name};
}

At place_of(Word given) {
    const std::optional<Place> place = guest::take<Place>(given);
    if (!place || place->size < sizeof(Place))
        return {kInvalid};
    const bool named = place->directory || place->length;
    if (named == (place->address != 0))
        return {kInvalid};
    if (!named)
        return address_of(static_cast<Word>(place->address));
    return name_of({static_cast<Word>(place->directory), static_cast<Word>(place->name),
                    static_cast<Word>(place->length)});
}

void set_outside(bool there) {
    outside().there = there;
}

Passage* passage_of(unsigned number) {
    const auto found = outside().passages.find(number);
    return found == outside().passages.end() ? nullptr : found->second.get();
}

void end_passage(unsigned number) {
    outside().passages.erase(number);
}

namespace {

// Out of the page: the connection is there when whoever is outside has taken it, or it is refused.
int open_outside(Guard& guard, const Address& to, Word out, Size until);

int give_connection(Guard& guard, Ref<Connection> connection, Word out) {
    const Word handle = guard.process().handles.add(Handle::connection, std::move(connection));
    return guest::give(out, handle) ? kOk : kInvalid;
}

// A name at which programs meet: one component of a directory the program holds.
struct Named {
    int error = kOk;
    Volume::Found found;
};

Named meeting_at(Guard& guard, files::Name name, bool makes) {
    const std::optional<std::string> text =
        guest::text(name.address, name.length, Volume::kNameLimit);
    if (!text || text->empty() || text->contains('/') || *text == "." || *text == "..")
        return {kInvalid};
    Volume::Found found = files::find_for(guard, name, !makes, makes);
    const int error = found.error;
    return {error, std::move(found)};
}

}  // namespace

int pair(Guard& guard, Size shape, Word first, Word second) {
    if (!known(shape))
        return kInvalid;
    Pair ends = new_pair(shape);
    if (const int error = give_connection(guard, ends.first, first))
        return error;
    return give_connection(guard, ends.second, second);
}

int listen(Guard& guard, Size shape, At at, Word out) {
    if (!known(shape))
        return kInvalid;
    if (at.error)
        return at.error;
    const Ref<Listener> listener = made<Listener>(shape);
    if (at.address) {
        if (shape)
            return kNotSupported;
        if (guard.process().off_network)
            return kPermission;
        if (reach_of(*at.address) == Reach::elsewhere)
            return kNotSupported;
        auto& listeners = loopback().listeners;
        if (!at.address->port)
            at.address->port = loopback().free(listeners);
        if (!at.address->port)
            return kNoSpace;
        if (listeners.contains(at.address->port))
            return kExists;
        listener->address = at.address;
        listeners.emplace(at.address->port, listener.get());
    } else {
        const Named name = meeting_at(guard, at.name, true);
        if (name.error)
            return name.error;
        if (name.found.node)
            return kExists;
        listener->name = made<Meeting>();
        listener->name->listener = listener.get();
        name.found.directory->add(name.found.name, listener->name);
    }
    const Word handle = guard.process().handles.add(Handle::listener, listener);
    return guest::give(out, handle) ? kOk : kInvalid;
}

Ref<Connection> next(Listener& listener) {
    if (listener.waiting.empty())
        return {};
    Ref<Connection> connection = std::move(listener.waiting.front());
    listener.waiting.pop_front();
    if (!listener.waiting.empty())
        listener.arrived.wake(1);
    return connection;
}

int accept(Guard& guard, Word number, Word out, Size until) {
    const Ref<Listener> listener(guard.process().handles.find<Listener>(Handle::listener, number));
    if (!listener)
        return kInvalid;
    while (listener->waiting.empty())
        if (listener->arrived.wait(guard, until) != Waited::woken)
            return kAgain;
    return give_connection(guard, next(*listener), out);
}

namespace {

int open_outside(Guard& guard, const Address& to, Word out, Size until) {
    if (!outside().there)
        return kNotSupported;
    const Pair ends = new_pair(0);
    ends.first->peer = to;
    ends.first->local = Address{.bytes = {}, .length = to.length == 4 ? 4u : 16u, .port = 0};
    const Ref<Passage> passage = new_passage(to);
    passage->end = ends.second;
    passage->stirred();
    while (!passage->opened)
        if (passage->opened_queue.wait(guard, until) != Waited::woken) {
            passage->over = true;
            passage->stirred();
            return kAgain;
        }
    if (*passage->opened) {
        end_passage(passage->number);
        return *passage->opened;
    }
    return give_connection(guard, ends.first, out);
}

}  // namespace

int open(Guard& guard, Size shape, const At& at, Word out, Size until) {
    if (!known(shape))
        return kInvalid;
    if (at.error)
        return at.error;
    Listener* listener = nullptr;
    if (at.address) {
        if (shape)
            return kNotSupported;
        if (guard.process().off_network)
            return kPermission;
        if (reach_of(*at.address) == Reach::elsewhere)
            return open_outside(guard, *at.address, out, until);
        const auto found = loopback().listeners.find(at.address->port);
        if (found != loopback().listeners.end())
            listener = found->second;
    } else {
        const Named name = meeting_at(guard, at.name, false);
        if (name.error)
            return name.error;
        if (name.found.node && name.found.node->kind == kind::other)
            listener = static_cast<const Meeting&>(*name.found.node).listener;
    }
    if (!listener)
        return kNotFound;
    if (listener->shape != shape)
        return kNotSupported;
    Pair ends = new_pair(shape);
    if (at.address) {
        const Address here = own_address(*at.address, loopback().free(std::map<Port, int>{}));
        const Address there = own_address(*at.address, at.address->port);
        ends.first->local = ends.second->peer = here;
        ends.first->peer = ends.second->local = there;
    }
    listener->waiting.push_back(ends.second);
    listener->arrived.wake(1);
    return give_connection(guard, ends.first, out);
}

int adopt(Guard& guard, Word number, Size shape, Word out) {
    Handles& handles = guard.process().handles;
    for (const Handle kind :
         {Handle::stream, Handle::owned_stream, Handle::file, Handle::connection}) {
        Stream* const stream = handles.find<Stream>(kind, number);
        if (!stream)
            continue;
        Connection* const connection = stream->connection();
        if (!connection || connection->shape != shape)
            return kInvalid;
        const Ref<Connection> held(connection);
        handles.remove(kind, number);
        return give_connection(guard, held, out);
    }
    return kInvalid;
}

int send(Guard& guard, Word number, Word message, Word sent) {
    const Ref<Connection> connection(connection_of(guard, number));
    if (!connection)
        return kInvalid;
    const Word done = connection->send(guard, message, kForever);
    if (done < 0)
        return static_cast<int>(-done);
    return !sent || guest::give(sent, as_size(done)) ? kOk : kInvalid;
}

int receive(Guard& guard, Word number, Word message) {
    const Ref<Connection> connection(connection_of(guard, number));
    if (!connection)
        return kInvalid;
    Size count = 0;
    const Word done = connection->receive(guard, message, kForever, count);
    return done < 0 ? static_cast<int>(-done) : kOk;
}

int shutdown(Guard& guard, Word number, int which) {
    Connection* const connection = connection_of(guard, number);
    return connection ? connection->shutdown(which) : kInvalid;
}

int endpoint(Guard& guard, Size kind, Word number, int which, Word out) {
    if (which != 0 && which != 1)
        return kInvalid;
    std::optional<Address> address;
    if (kind == static_cast<Size>(Handle::connection)) {
        const Connection* const connection = connection_of(guard, number);
        if (!connection)
            return kInvalid;
        address = which ? connection->local : connection->peer;
    } else if (kind == static_cast<Size>(Handle::listener)) {
        const Listener* const listener =
            guard.process().handles.find<Listener>(Handle::listener, number);
        if (!listener)
            return kInvalid;
        if (which)
            address = listener->address;
    } else {
        return kInvalid;
    }
    if (!address)
        return kNotSupported;
    return guest::give(out, *address) ? kOk : kInvalid;
}

int limits(Size shape, Word bytes, Word handles) {
    if (!known(shape))
        return kInvalid;
    const Size most = shape & shape::message ? Flow::kMessage : Flow::kStream;
    const Size count = shape & shape::handles ? Flow::kHandles : 0;
    return (!bytes || guest::give(bytes, most)) && (!handles || guest::give(handles, count))
               ? kOk
               : kInvalid;
}

// --- datagrams -----------------------------------------------------------------------------------

int open_datagram(Guard& guard, Word local, Word out) {
    if (guard.process().off_network)
        return kPermission;
    Address address{.length = 4};
    if (local) {
        const std::optional<Address> given = guest::take<Address>(local);
        if (!given || given->port > 65535)
            return kInvalid;
        const Reach reach = reach_of(*given);
        if (reach == Reach::nowhere)
            return kInvalid;
        if (reach == Reach::elsewhere)
            return kNotSupported;
        address = *given;
    }
    auto& datagrams = loopback().datagrams;
    if (!address.port)
        address.port = loopback().free(datagrams);
    if (!address.port)
        return kNoSpace;
    if (datagrams.contains(address.port))
        return kExists;
    const Ref<Datagram> datagram = made<Datagram>(address);
    datagrams.emplace(address.port, datagram.get());
    const Word handle = guard.process().handles.add(Handle::datagram, datagram);
    return guest::give(out, handle) ? kOk : kInvalid;
}

int datagram_local(Guard& guard, Word number, Word out) {
    const Datagram* const datagram =
        guard.process().handles.find<Datagram>(Handle::datagram, number);
    return datagram && guest::give(out, datagram->address) ? kOk : kInvalid;
}

Word send_to(Guard& guard, Word number, Word from, Word size, Word to) {
    constexpr Size kLongest = 65507;
    Datagram* const datagram = guard.process().handles.find<Datagram>(Handle::datagram, number);
    const std::optional<Address> address = guest::take<Address>(to);
    if (!datagram || !address || reach_of(*address) == Reach::nowhere)
        return -kInvalid;
    std::optional<std::string> bytes = guest::text(from, size, kLongest);
    if (!bytes)
        return -kInvalid;
    if (reach_of(*address) == Reach::elsewhere) {
        if (!outside().there)
            return -kNotSupported;
        Passage* passage = passage_of(datagram->passage);
        if (!passage) {
            passage = new_passage(*address).get();
            passage->datagram = datagram;
            datagram->passage = passage->number;
        }
        if (passage->letters.size() < Datagram::kWaiting)
            passage->letters.push_back({std::move(*bytes), *address});
        passage->stirred();
        return size;
    }
    // Where nobody receives, or nobody takes what waits already, it is lost.
    const auto found = loopback().datagrams.find(address->port);
    if (found != loopback().datagrams.end() && found->second->letters.size() < Datagram::kWaiting) {
        found->second->letters.push_back(
            {std::move(*bytes), own_address(*address, datagram->address.port)});
        found->second->arrived.wake(1);
    }
    return size;
}

Word receive_from(Guard& guard, Word number, Word to, Word size, Word from, Size until) {
    const Ref<Datagram> datagram(guard.process().handles.find<Datagram>(Handle::datagram, number));
    if (!datagram)
        return -kInvalid;
    while (datagram->letters.empty())
        if (datagram->arrived.wait(guard, until) != Waited::woken)
            return -kAgain;
    const Datagram::Letter letter = std::move(datagram->letters.front());
    datagram->letters.pop_front();
    const Size moved = std::min<Size>(letter.bytes.size(), as_size(size));
    if (moved && !host::write(as_size(to), letter.bytes.data(), moved))
        return -kInvalid;
    if (from && !guest::give(from, letter.from))
        return -kInvalid;
    return static_cast<Word>(moved);
}

}  // namespace connections

}  // namespace okweb
