module openkal.web.carrier;
import std;
import :wire;

namespace okweb::carrier {

namespace {

std::optional<Address> of_four(std::string_view text) {
    Address address;
    std::size_t index = 0;
    for (const auto part : std::views::split(text, '.')) {
        const std::string_view digits(part);
        unsigned value = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (index == 4 || digits.empty() || digits.size() > 3 || error != std::errc{} ||
            end != digits.data() + digits.size() || value > 255)
            return std::nullopt;
        address.bytes[index++] = static_cast<std::uint8_t>(value);
    }
    return index == 4 ? std::optional(address) : std::nullopt;
}

// The groups of one side of `::', and the last as four numbers where it is written so.
std::optional<std::vector<std::uint8_t>> groups(std::string_view text) {
    std::vector<std::uint8_t> bytes;
    if (text.empty())
        return bytes;
    for (const auto part : std::views::split(text, ':')) {
        const std::string_view digits(part);
        if (digits.contains('.')) {
            const std::optional<Address> four = of_four(digits);
            if (!four || digits.data() + digits.size() != text.data() + text.size())
                return std::nullopt;
            bytes.append_range(std::span(four->bytes).first(4));
            continue;
        }
        unsigned value = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
        if (digits.empty() || digits.size() > 4 || error != std::errc{} ||
            end != digits.data() + digits.size())
            return std::nullopt;
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
        bytes.push_back(static_cast<std::uint8_t>(value));
    }
    return bytes;
}

}  // namespace

std::optional<Address> address_of(std::string_view text, std::uint16_t port) {
    if (!text.contains(':')) {
        std::optional<Address> address = of_four(text);
        if (address)
            address->port = port;
        return address;
    }
    text = text.substr(0, text.find('%'));
    const std::size_t gap = text.find("::");
    const auto first = groups(text.substr(0, gap));
    const auto last = groups(gap == text.npos ? std::string_view{} : text.substr(gap + 2));
    if (!first || !last)
        return std::nullopt;
    const std::size_t given = first->size() + last->size();
    if (gap == text.npos ? given != 16 : given > 14)
        return std::nullopt;
    Address address{.length = 16, .port = port};
    std::ranges::copy(*first, address.bytes.begin());
    std::ranges::copy(*last, address.bytes.end() - static_cast<std::ptrdiff_t>(last->size()));
    return address;
}

std::string text_of(const Address& address) {
    std::string text;
    if (address.length == 4) {
        for (std::size_t index = 0; index < 4; ++index)
            text += std::format("{}{}", index ? "." : "", address.bytes[index]);
        return text;
    }
    for (std::size_t index = 0; index < 16; index += 2)
        text += std::format("{}{:x}", index ? ":" : "",
                            address.bytes[index] << 8 | address.bytes[index + 1]);
    return text;
}

namespace wire {

std::string number(std::uint32_t value) {
    std::string bytes(4, '\0');
    for (int index = 0; index < 4; ++index)
        bytes[index] = static_cast<char>(value >> (8 * index));
    return bytes;
}

std::optional<std::uint32_t> read_number(std::string_view from) {
    if (from.size() < 4)
        return std::nullopt;
    std::uint32_t value = 0;
    for (int index = 0; index < 4; ++index)
        value |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(from[index])) << (8 * index);
    return value;
}

std::string text(std::string_view bytes) {
    return number(static_cast<std::uint32_t>(bytes.size())).append(bytes);
}

std::optional<std::string_view> take_text(std::string_view& from) {
    const std::optional<std::uint32_t> size = read_number(from);
    if (!size || from.size() - 4 < *size)
        return std::nullopt;
    const std::string_view taken = from.substr(4, *size);
    from.remove_prefix(4 + std::size_t{*size});
    return taken;
}

std::optional<Frame> read(std::string_view message) {
    if (message.size() < kHead)
        return std::nullopt;
    const auto kind = static_cast<Kind>(message[0]);
    if (kind < Kind::open || kind > Kind::hello)
        return std::nullopt;
    return Frame{kind, *read_number(message.substr(1)), message.substr(kHead)};
}

std::string written(Kind kind, std::uint32_t way, std::initializer_list<std::string_view> rest) {
    std::string message(1, static_cast<char>(kind));
    message += number(way);
    for (const std::string_view part : rest)
        message += part;
    return message;
}

std::string written(const Address& address) {
    std::string bytes(1, static_cast<char>(address.length));
    for (std::size_t index = 0; index < address.length; ++index)
        bytes += static_cast<char>(address.bytes[index]);
    bytes += static_cast<char>(address.port);
    bytes += static_cast<char>(address.port >> 8);
    return bytes;
}

std::optional<Address> take_address(std::string_view& from) {
    if (from.empty())
        return std::nullopt;
    Address address{.length = static_cast<std::uint8_t>(from[0])};
    const std::size_t size = std::size_t{3} + address.length;
    if ((address.length != 4 && address.length != 16) || from.size() < size)
        return std::nullopt;
    for (std::size_t index = 0; index < address.length; ++index)
        address.bytes[index] = static_cast<std::uint8_t>(from[1 + index]);
    address.port =
        static_cast<std::uint16_t>(static_cast<std::uint8_t>(from[1 + address.length]) |
                                   static_cast<std::uint8_t>(from[2 + address.length]) << 8);
    from.remove_prefix(size);
    return address;
}

}  // namespace wire
}  // namespace okweb::carrier
