module openkal.web.carrier;
import std;
import :socket;
import :way;
import :wire;

namespace okweb::carrier {

namespace {

constexpr std::size_t kSome = 65536;

// A name server at this system's loopback would be at the page's own there: the page is given an
// address that is nobody's (RFC 5737) in its place.
bool is_loopback(const Address& address) {
    return address.length == 4 && address.bytes[0] == 127;
}
Address name_server(const Address& server, std::size_t index) {
    if (!is_loopback(server))
        return server;
    constexpr std::uint8_t kFirst = 53;
    return {.bytes = {192, 0, 2, static_cast<std::uint8_t>(kFirst + index)}, .port = server.port};
}

std::string said(int error) {
    return std::string(1, static_cast<char>(error));
}

}  // namespace

Ways::Ways(Reach reach, std::function<void(std::string)> say)
    : reach_(std::move(reach)),
      say_(std::move(say)),
      name_servers_(name_servers()),
      buffer_(kSome) {
    std::string text = R"({"nameservers": [)";
    for (std::size_t index = 0; index < name_servers_.size(); ++index)
        text += std::format("{}\"{}\"", index ? ", " : "",
                            text_of(name_server(name_servers_[index], index)));
    say_(wire::written(wire::Kind::hello, 0, {text + "]}"}));
}

bool Ways::heard(std::string_view message) {
    const std::optional<wire::Frame> frame = wire::read(message);
    if (!frame)
        return false;
    const auto [kind, way, rest] = *frame;
    if (kind == wire::Kind::open)
        return open(way, rest);
    if (kind == wire::Kind::close) {
        connections_.erase(way);
        endpoints_.erase(way);
        return true;
    }
    if (const auto endpoint = endpoints_.find(way); endpoint != endpoints_.end()) {
        if (kind == wire::Kind::letter)
            send_letter(endpoint->second, rest);
        return kind == wire::Kind::letter;
    }
    const auto found = connections_.find(way);
    if (found == connections_.end())
        return kind != wire::Kind::hello;  // it was refused or broke, and the page has yet to hear
    Connection& connection = found->second;
    switch (kind) {
        case wire::Kind::bytes:
            if (connection.finishes || connection.out.size() + rest.size() > wire::kWindow)
                return false;
            connection.out += rest;
            go_on(way, connection, false, connection.is_open);
            return true;
        case wire::Kind::room:
            {
                const std::optional<std::uint32_t> more = wire::read_number(rest);
                if (!more || connection.room + *more > wire::kWindow)
                    return false;
                connection.room += *more;
                return true;
            }
        case wire::Kind::finish:
            connection.finishes = true;
            go_on(way, connection, false, connection.is_open);
            return true;
        default:
            return false;
    }
}

std::optional<Address> Ways::reached(const Address& address) const {
    for (std::size_t index = 0; index < name_servers_.size(); ++index)
        if (name_server(name_servers_[index], index) == address)
            return name_servers_[index];
    if (reach_.loopback_as && address.bytes == reach_.loopback_as->bytes)
        return Address{.bytes = {127, 0, 0, 1}, .port = address.port};
    return reach_.allowed(address) ? std::optional(address) : std::nullopt;
}

Address Ways::shown(const Address& address) const {
    for (std::size_t index = 0; index < name_servers_.size(); ++index)
        if (name_servers_[index] == address)
            return name_server(address, index);
    if (reach_.loopback_as && is_loopback(address)) {
        Address other = *reach_.loopback_as;
        other.port = address.port;
        return other;
    }
    return address;
}

bool Ways::open(std::uint32_t way, std::string_view rest) {
    if (rest.empty() || connections_.contains(way) || endpoints_.contains(way))
        return false;
    const bool is_endpoint = rest[0] == 1;
    rest.remove_prefix(1);
    const std::optional<Address> address = wire::take_address(rest);
    if (!address)
        return false;
    const auto refuse = [&](int error) {
        say_(wire::written(wire::Kind::open, way, {said(error), wire::written(Address{})}));
        return true;
    };
    if (connections_.size() + endpoints_.size() >= reach_.most)
        return is_endpoint || refuse(error::kNoSpace);
    if (is_endpoint) {
        endpoints_.try_emplace(way);
        return true;
    }
    const std::optional<Address> to = reached(*address);
    std::expected<Socket, int> socket = to ? connect(*to) : std::unexpected(error::kPermission);
    if (!socket)
        return refuse(socket.error());
    connections_.try_emplace(way, Connection{.socket = std::move(*socket)});
    return true;
}

void Ways::send_letter(Endpoint& endpoint, std::string_view rest) {
    const std::optional<Address> address = wire::take_address(rest);
    const std::optional<Address> to = address ? reached(*address) : std::nullopt;
    if (!to)
        return;
    Socket& socket = to->length == 4 ? endpoint.four : endpoint.six;
    if (!socket)
        if (std::expected<Socket, int> made = letters(to->length))
            socket = std::move(*made);
    if (socket)
        socket.write_letter(rest, *to);
}

void Ways::watch(std::vector<Watched>& all, bool holds_back) {
    watched_.clear();
    for (const auto& [way, connection] : connections_) {
        const bool reads =
            !holds_back && connection.is_open && !connection.is_finished && connection.room > 0;
        const bool writes = !connection.is_open || !connection.out.empty();
        watched_.push_back({way, 0});
        // One that waits for neither has a place, and is asked about nothing.
        all.push_back({reads || writes ? connection.socket.descriptor() : -1, reads, writes});
    }
    for (const auto& [way, endpoint] : endpoints_)
        for (const auto& [socket, length] : {std::pair(&endpoint.four, std::uint8_t{4}),
                                             std::pair(&endpoint.six, std::uint8_t{16})})
            if (*socket) {
                watched_.push_back({way, length});
                all.push_back({socket->descriptor(), !holds_back, false});
            }
}

void Ways::stirred(std::span<const Watched> all) {
    for (std::size_t index = 0; index < std::min(all.size(), watched_.size()); ++index) {
        const Watched& each = all[index];
        if (!each.readable && !each.writable)
            continue;
        const auto [way, length] = watched_[index];
        if (length) {
            if (const auto found = endpoints_.find(way); found != endpoints_.end())
                take_letters(way, length == 4 ? found->second.four : found->second.six);
        } else if (const auto found = connections_.find(way); found != connections_.end()) {
            go_on(way, found->second, each.readable, each.writable);
        }
    }
}

// Does what can be done now. A connection that breaks is forgotten; the page closes its way.
void Ways::go_on(std::uint32_t way, Connection& connection, bool readable, bool writable) {
    if (!connection.is_open) {
        if (!writable)
            return;
        if (const int refusal = connection.socket.refusal()) {
            say_(wire::written(wire::Kind::open, way, {said(refusal), wire::written(Address{})}));
            connections_.erase(way);
            return;
        }
        connection.is_open = true;
        say_(wire::written(wire::Kind::open, way,
                           {said(0), wire::written(connection.socket.local())}));
    }
    const auto break_off = [&] {
        if (!connection.is_finished)
            say_(wire::written(wire::Kind::finish, way, {}));
        connections_.erase(way);
    };
    if (writable && !connection.out.empty()) {
        const Moved moved = connection.socket.write(connection.out);
        if (moved.state == Moved::State::broken)
            return break_off();
        connection.out.erase(0, moved.size);
        if (moved.size)
            say_(wire::written(wire::Kind::room, way,
                               {wire::number(static_cast<std::uint32_t>(moved.size))}));
    }
    if (connection.finishes && connection.out.empty())
        connection.socket.finish();
    if (!readable || connection.is_finished || !connection.room)
        return;
    const Moved moved =
        connection.socket.read(std::span(buffer_).first(std::min(kSome, connection.room)));
    switch (moved.state) {
        case Moved::State::some:
            connection.room -= moved.size;
            return say_(wire::written(wire::Kind::bytes, way, {{buffer_.data(), moved.size}}));
        case Moved::State::over:
            connection.is_finished = true;
            return say_(wire::written(wire::Kind::finish, way, {}));
        case Moved::State::broken:
            return break_off();
        case Moved::State::later:
            return;
    }
}

void Ways::take_letters(std::uint32_t way, Socket& socket) {
    // A few at a time, so that no endpoint keeps the others waiting.
    constexpr int kAtOnce = 16;
    for (int count = 0; count < kAtOnce; ++count) {
        Address from;
        const Moved moved = socket.read_letter(buffer_, from);
        if (moved.state != Moved::State::some)
            return;
        say_(wire::written(wire::Kind::letter, way,
                           {wire::written(shown(from)), {buffer_.data(), moved.size}}));
    }
}

}  // namespace okweb::carrier
