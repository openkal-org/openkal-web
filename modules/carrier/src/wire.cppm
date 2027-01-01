// What the page and the carrier say to each other (docs/spec/carrier.md, 2 to 4).
export module openkal.web.carrier:wire;
import std;

export namespace okweb::carrier {

struct Address {
    std::array<std::uint8_t, 16> bytes{};
    std::uint8_t length = 4;  // or 16
    std::uint16_t port = 0;
    bool operator==(const Address&) const = default;
};
// Of digits, as in `192.0.2.1' and `2001:db8::1'.
std::optional<Address> address_of(std::string_view text, std::uint16_t port = 0);
std::string text_of(const Address& address);
// Whether it is an address of the Internet, which is the same to everybody: none of a local
// network, of one machine, of several at once, nor one that has such an address in it.
bool is_public(const Address& address);

namespace wire {

enum class Kind : std::uint8_t { open = 1, bytes, finish, close, room, letter, hello };

inline constexpr std::string_view kProtocol = "openkal-carrier";
// Bytes that may be on their way before the other side says that it took some.
inline constexpr std::size_t kWindow = 1 << 20;

inline constexpr std::size_t kHead = 5;  // one byte of kind, and a number

struct Frame {
    Kind kind;
    std::uint32_t way;
    std::string_view rest;
};
std::optional<Frame> read(std::string_view message);
std::string written(Kind kind, std::uint32_t way, std::initializer_list<std::string_view> rest);

// Numbers are little-endian.
std::string number(std::uint32_t value);
std::optional<std::uint32_t> read_number(std::string_view from);
// Its length and itself; and one that `from' begins with, and `from' without it.
std::string text(std::string_view bytes);
std::optional<std::string_view> take_text(std::string_view& from);

std::string written(const Address& address);
// The address, and `from' without it.
std::optional<Address> take_address(std::string_view& from);

}  // namespace wire
}  // namespace okweb::carrier
