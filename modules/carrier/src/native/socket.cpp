module;
#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <resolv.h>
#include <sys/socket.h>
#include <unistd.h>
module openkal.web.carrier;
import std;
import :socket;
import :wire;

namespace okweb::carrier {

namespace {

union Place {
    sockaddr any;
    sockaddr_in four;
    sockaddr_in6 six;
    sockaddr_storage room;
};

socklen_t place_of(const Address& address, Place& place) {
    std::memset(&place, 0, sizeof place);
    if (address.length == 4) {
        place.four.sin_family = AF_INET;
        place.four.sin_port = htons(address.port);
        std::memcpy(&place.four.sin_addr, address.bytes.data(), 4);
        return sizeof place.four;
    }
    place.six.sin6_family = AF_INET6;
    place.six.sin6_port = htons(address.port);
    std::memcpy(&place.six.sin6_addr, address.bytes.data(), 16);
    return sizeof place.six;
}

std::optional<Address> address_at(const Place& place) {
    Address address;
    if (place.any.sa_family == AF_INET) {
        address.port = ntohs(place.four.sin_port);
        std::memcpy(address.bytes.data(), &place.four.sin_addr, 4);
        return address;
    }
    if (place.any.sa_family != AF_INET6)
        return std::nullopt;
    address.length = 16;
    address.port = ntohs(place.six.sin6_port);
    std::memcpy(address.bytes.data(), &place.six.sin6_addr, 16);
    return address;
}

int as_openkal(int number) {
    switch (number) {
        case 0:
            return 0;
        case ECONNREFUSED:
            return error::kNotFound;
        case EACCES:
        case EPERM:
            return error::kPermission;
        default:
            return error::kIo;
    }
}

// None waits, none is left to a program this one starts, and none ends this one by a signal.
void prepare(int descriptor) {
    ::fcntl(descriptor, F_SETFL, ::fcntl(descriptor, F_GETFL) | O_NONBLOCK);
    ::fcntl(descriptor, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int yes = 1;
    ::setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#endif
}

std::expected<Socket, int> opened(int family, int kind) {
    const int descriptor = ::socket(family, kind, 0);
    if (descriptor < 0)
        return std::unexpected(as_openkal(errno));
    prepare(descriptor);
    return Socket(descriptor);
}

// What a call that moves bytes answered.
Moved moved(ssize_t size) {
    if (size > 0)
        return {Moved::State::some, static_cast<std::size_t>(size)};
    if (size == 0)
        return {Moved::State::over};
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
        return {Moved::State::later};
    return {Moved::State::broken};
}

#ifdef MSG_NOSIGNAL
constexpr int kQuiet = MSG_NOSIGNAL;
#else
constexpr int kQuiet = 0;
#endif

}  // namespace

Socket::~Socket() {
    if (descriptor_ >= 0)
        ::close(descriptor_);
}

Moved Socket::read(std::span<char> to) {
    return moved(::recv(descriptor_, to.data(), to.size(), 0));
}

Moved Socket::write(std::string_view from) {
    if (from.empty())
        return {Moved::State::later};
    return moved(::send(descriptor_, from.data(), from.size(), kQuiet));
}

void Socket::finish() {
    ::shutdown(descriptor_, SHUT_WR);
}

Moved Socket::read_letter(std::span<char> to, Address& from) {
    Place place;
    socklen_t size = sizeof place;
    const ssize_t got = ::recvfrom(descriptor_, to.data(), to.size(), 0, &place.any, &size);
    if (got < 0)
        return moved(got);
    const std::optional<Address> address = address_at(place);
    if (!address)
        return {Moved::State::broken};
    from = *address;
    return {Moved::State::some, static_cast<std::size_t>(got)};  // one may be empty
}

void Socket::write_letter(std::string_view letter, const Address& to) {
    Place place;
    const socklen_t size = place_of(to, place);
    ::sendto(descriptor_, letter.data(), letter.size(), kQuiet, &place.any, size);
}

std::optional<Socket> Socket::accept() {
    const int descriptor = ::accept(descriptor_, nullptr, nullptr);
    if (descriptor < 0)
        return std::nullopt;
    prepare(descriptor);
    const int yes = 1;
    ::setsockopt(descriptor, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
    return Socket(descriptor);
}

int Socket::refusal() {
    int number = 0;
    socklen_t size = sizeof number;
    if (::getsockopt(descriptor_, SOL_SOCKET, SO_ERROR, &number, &size))
        number = errno;
    return as_openkal(number);
}

Address Socket::local() {
    Place place;
    socklen_t size = sizeof place;
    if (::getsockname(descriptor_, &place.any, &size))
        return {};
    return address_at(place).value_or(Address{});
}

std::expected<Socket, int> listen(std::uint16_t port) {
    std::expected<Socket, int> socket = opened(AF_INET, SOCK_STREAM);
    if (!socket)
        return socket;
    // The port is taken again though connections that were there are not forgotten yet.
    const int yes = 1;
    ::setsockopt(socket->descriptor(), SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    Place place;
    const socklen_t size = place_of({.bytes = {127, 0, 0, 1}, .length = 4, .port = port}, place);
    constexpr int kWaiting = 64;
    if (::bind(socket->descriptor(), &place.any, size) || ::listen(socket->descriptor(), kWaiting))
        return std::unexpected(errno == EADDRINUSE ? error::kPermission : as_openkal(errno));
    return socket;
}

std::expected<Socket, int> connect(const Address& to) {
    std::expected<Socket, int> socket = opened(to.length == 4 ? AF_INET : AF_INET6, SOCK_STREAM);
    if (!socket)
        return socket;
    const int yes = 1;
    ::setsockopt(socket->descriptor(), IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
    Place place;
    const socklen_t size = place_of(to, place);
    if (::connect(socket->descriptor(), &place.any, size) && errno != EINPROGRESS)
        return std::unexpected(as_openkal(errno));
    return socket;
}

std::expected<Socket, int> letters(std::uint8_t length) {
    std::expected<Socket, int> socket = opened(length == 4 ? AF_INET : AF_INET6, SOCK_DGRAM);
    if (!socket)
        return socket;
    // A port of its own before the first letter, so that one can be answered.
    Place place;
    const socklen_t size = place_of({.length = length}, place);
    if (::bind(socket->descriptor(), &place.any, size))
        return std::unexpected(as_openkal(errno));
    return socket;
}

std::vector<Address> name_servers() {
    std::vector<Address> all;
    struct __res_state state;
    std::memset(&state, 0, sizeof state);
    if (::res_ninit(&state))
        return all;
#ifdef __APPLE__
    res_sockaddr_union servers[MAXNS];
    const int count = ::res_getservers(&state, servers, MAXNS);
    for (int index = 0; index < count; ++index) {
        Place place;
        std::memset(&place, 0, sizeof place);
        std::memcpy(&place, &servers[index], std::min(sizeof place, sizeof servers[index]));
        if (const std::optional<Address> address = address_at(place))
            all.push_back(*address);
    }
    ::res_ndestroy(&state);
#else
    for (int index = 0; index < state.nscount; ++index) {
        Place place;
        std::memset(&place, 0, sizeof place);
        place.four = state.nsaddr_list[index];
        if (const std::optional<Address> address = address_at(place))
            all.push_back(*address);
    }
    ::res_nclose(&state);
#endif
    return all;
}

bool reaches_internet(const Address& address) {
    return is_public(address) && !is_own(address);
}

bool is_own(const Address& given) {
    Address address = given;
    // An address of four bytes is written in sixteen as well.
    constexpr std::array<std::uint8_t, 12> kFour{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (address.length == 16 && std::ranges::equal(std::span(address.bytes).first(12), kFour)) {
        std::ranges::copy(std::span(given.bytes).last(4), address.bytes.begin());
        address.length = 4;
    }
    const std::span<const std::uint8_t> bytes(address.bytes.data(), address.length);
    const auto is_zero = [](std::uint8_t byte) { return byte == 0; };
    if (address.length == 4 && (bytes[0] == 127 || bytes[0] == 0))
        return true;
    if (address.length == 16 && std::ranges::all_of(bytes.first(15), is_zero) && bytes[15] <= 1)
        return true;
    ifaddrs* first = nullptr;
    if (::getifaddrs(&first))
        return true;  // what cannot be told apart is not reached
    bool found = false;
    for (const ifaddrs* each = first; each && !found; each = each->ifa_next) {
        if (!each->ifa_addr)
            continue;
        const int family = each->ifa_addr->sa_family;
        if (family != AF_INET && family != AF_INET6)
            continue;
        Place place;
        std::memcpy(&place, each->ifa_addr,
                    family == AF_INET ? sizeof place.four : sizeof place.six);
        const std::optional<Address> own = address_at(place);
        found = own && own->length == address.length &&
                std::ranges::equal(std::span(own->bytes).first(own->length), bytes);
    }
    ::freeifaddrs(first);
    return found;
}

void wait(std::span<Watched> all) {
    std::vector<pollfd> asked;
    asked.reserve(all.size());
    for (const Watched& each : all)
        asked.push_back(
            {each.descriptor,
             static_cast<short>((each.reads ? POLLIN : 0) | (each.writes ? POLLOUT : 0)), 0});
    if (::poll(asked.data(), static_cast<nfds_t>(asked.size()), -1) <= 0)
        return;
    for (std::size_t index = 0; index < all.size(); ++index) {
        // One that is broken says so to whoever reads or writes it.
        const short said = asked[index].revents;
        const bool is_broken = said & (POLLERR | POLLHUP | POLLNVAL);
        all[index].readable = all[index].reads && ((said & POLLIN) || is_broken);
        all[index].writable = all[index].writes && ((said & POLLOUT) || is_broken);
    }
}

Bell::Bell() {
    int ends[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, ends))
        return;
    for (const int end : ends)
        prepare(end);
    heard_ = Socket(ends[0]);
    rung_ = Socket(ends[1]);
}

void Bell::ring() {
    rung_.write("!");
}

void Bell::silence() {
    std::array<char, 64> some;
    while (heard_.read(some).state == Moved::State::some) {}
}

}  // namespace okweb::carrier
