module openkal.web.carrier;
import std;
import :http;

namespace okweb::carrier::http {

namespace {

constexpr std::size_t kHeadLimit = 16 << 10;
constexpr std::size_t kBodyLimit = 4 << 20;

std::string small(std::string_view text) {
    std::string made(text);
    for (char& each : made)
        if (each >= 'A' && each <= 'Z')
            each = static_cast<char>(each - 'A' + 'a');
    return made;
}

std::string_view trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == text.npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// Whether a word is among those that a field lists.
bool lists(std::string_view field, std::string_view word) {
    for (const auto part : std::views::split(field, ','))
        if (small(trimmed(std::string_view(part))) == word)
            return true;
    return false;
}

// SHA-1 (FIPS 180-4), which RFC 6455 has the key answered with. It protects nothing here.
std::array<std::uint8_t, 20> sha1(std::string text) {
    const std::uint64_t bits = text.size() * 8;
    text += '\x80';
    text.append((56 - text.size() % 64 + 64) % 64, '\0');
    for (int shift = 56; shift >= 0; shift -= 8)
        text += static_cast<char>(bits >> shift);
    std::array<std::uint32_t, 5> state{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    for (std::size_t block = 0; block < text.size(); block += 64) {
        std::array<std::uint32_t, 80> words{};
        for (std::size_t index = 0; index < 64; ++index)
            words[index / 4] =
                words[index / 4] << 8 | static_cast<std::uint8_t>(text[block + index]);
        for (std::size_t index = 16; index < 80; ++index)
            words[index] = std::rotl(words[index - 3] ^ words[index - 8] ^ words[index - 14] ^
                                         words[index - 16],
                                     1);
        auto [a, b, c, d, e] = state;
        for (std::size_t index = 0; index < 80; ++index) {
            const auto [mixed, constant] = index < 20   ? std::pair((b & c) | (~b & d), 0x5a827999u)
                                           : index < 40 ? std::pair(b ^ c ^ d, 0x6ed9eba1u)
                                           : index < 60
                                               ? std::pair((b & c) | (b & d) | (c & d), 0x8f1bbcdcu)
                                               : std::pair(b ^ c ^ d, 0xca62c1d6u);
            const std::uint32_t next = std::rotl(a, 5) + mixed + e + constant + words[index];
            e = std::exchange(d, std::exchange(c, std::rotl(std::exchange(b, a), 30)));
            a = next;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
    }
    std::array<std::uint8_t, 20> digest{};
    for (std::size_t index = 0; index < digest.size(); ++index)
        digest[index] = static_cast<std::uint8_t>(state[index / 4] >> (24 - index % 4 * 8));
    return digest;
}

std::string base64(std::span<const std::uint8_t> bytes) {
    constexpr std::string_view kDigits =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const std::size_t some = std::min<std::size_t>(3, bytes.size() - at);
        std::uint32_t group = 0;
        for (std::size_t index = 0; index < 3; ++index)
            group = group << 8 | (index < some ? bytes[at + index] : 0u);
        for (std::size_t index = 0; index < 4; ++index)
            text += index <= some ? kDigits[group >> (18 - index * 6) & 63] : '=';
    }
    return text;
}

enum Operation : std::uint8_t {
    kMore = 0,
    kText = 1,
    kBinary = 2,
    kClose = 8,
    kPing = 9,
    kPong = 10
};

std::string frame(Operation operation, std::string_view bytes) {
    std::string made(1, static_cast<char>(0x80 | operation));
    const std::uint64_t size = bytes.size();
    const int wide = size < 126 ? 0 : size < 65536 ? 2 : 8;
    made += static_cast<char>(wide == 0 ? size : wide == 2 ? 126 : 127);
    for (int index = wide - 1; index >= 0; --index)
        made += static_cast<char>(size >> (8 * index));
    return made += bytes;
}

}  // namespace

std::string_view Request::field(std::string_view name) const {
    const auto found = fields.find(name);
    return found == fields.end() ? std::string_view{} : std::string_view(found->second);
}

Requests::State Requests::next(Request& request) {
    const std::size_t end = bytes_.find("\r\n\r\n");
    if (end == bytes_.npos)
        return bytes_.size() > kHeadLimit ? State::wrong : State::more;
    if (end > kHeadLimit)
        return State::wrong;
    request = {};
    bool is_first = true;
    for (const auto part :
         std::views::split(std::string_view(bytes_).substr(0, end), std::string_view("\r\n"))) {
        const std::string_view line(part);
        if (std::exchange(is_first, false)) {
            const std::size_t method = line.find(' ');
            const std::size_t target = line.rfind(' ');
            if (method == line.npos || target <= method ||
                !line.substr(target).starts_with(" HTTP/1."))
                return State::wrong;
            request.method = line.substr(0, method);
            const std::string_view path = line.substr(method + 1, target - method - 1);
            if (!path.starts_with('/'))
                return State::wrong;
            request.path = path.substr(0, path.find_first_of("?#"));
            continue;
        }
        const std::size_t colon = line.find(':');
        if (colon == line.npos || !colon || line.find_first_of(" \t") < colon)
            return State::wrong;
        request.fields.insert_or_assign(small(line.substr(0, colon)),
                                        std::string(trimmed(line.substr(colon + 1))));
    }
    // A body in chunks is nothing a page of ours sends, and one that is misread is a request more.
    if (!request.field("transfer-encoding").empty())
        return State::wrong;
    std::size_t size = 0;
    if (const std::string_view said = request.field("content-length"); !said.empty()) {
        const auto [last, error] = std::from_chars(said.data(), said.data() + said.size(), size);
        if (error != std::errc{} || last != said.data() + said.size() || size > kBodyLimit)
            return State::wrong;
    }
    if (bytes_.size() - end - 4 < size)
        return State::more;
    request.body = bytes_.substr(end + 4, size);
    bytes_.erase(0, end + 4 + size);
    return State::request;
}

std::string moved_to(std::string_view path) {
    return std::
        format("HTTP/1.1 308 Permanent Redirect\r\nLocation: {}\r\nContent-Length: 0\r\n\r\n",
               path);
}

std::string head(int status, std::string_view type, std::uint64_t size) {
    const std::string_view reason = status == 200   ? "OK"
                                    : status == 400 ? "Bad Request"
                                    : status == 404 ? "Not Found"
                                    : status == 405 ? "Method Not Allowed"
                                                    : "Error";
    return std::format("HTTP/1.1 {} {}\r\n"
                       "Content-Type: {}\r\n"
                       "Content-Length: {}\r\n"
                       "Cache-Control: no-store\r\n"
                       "X-Content-Type-Options: nosniff\r\n"
                       "Cross-Origin-Opener-Policy: same-origin\r\n"
                       "Cross-Origin-Embedder-Policy: require-corp\r\n"
                       "Cross-Origin-Resource-Policy: same-origin\r\n\r\n",
                       status, reason, type, size);
}

std::string_view type_of(std::string_view path) {
    constexpr std::pair<std::string_view, std::string_view> kTypes[] = {
        {".html", "text/html; charset=utf-8"},
        {".js", "text/javascript; charset=utf-8"},
        {".css", "text/css; charset=utf-8"},
        {".json", "application/json"},
        {".wasm", "application/wasm"},
        {".svg", "image/svg+xml"},
        {".png", "image/png"},
        {".woff2", "font/woff2"},
    };
    for (const auto& [suffix, type] : kTypes)
        if (path.ends_with(suffix))
            return type;
    return "application/octet-stream";
}

bool asks_for_socket(const Request& request, std::string_view protocol) {
    return request.method == "GET" && small(request.field("upgrade")) == "websocket" &&
           lists(request.field("connection"), "upgrade") &&
           request.field("sec-websocket-version") == "13" &&
           !request.field("sec-websocket-key").empty() &&
           lists(request.field("sec-websocket-protocol"), protocol);
}

std::string accepted(std::string_view key) {
    return base64(sha1(std::string(key) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

std::string socket_head(const Request& request, std::string_view protocol) {
    return std::format("HTTP/1.1 101 Switching Protocols\r\n"
                       "Upgrade: websocket\r\n"
                       "Connection: Upgrade\r\n"
                       "Sec-WebSocket-Accept: {}\r\n"
                       "Sec-WebSocket-Protocol: {}\r\n\r\n",
                       accepted(request.field("sec-websocket-key")), protocol);
}

std::string message(std::string_view bytes) {
    return frame(kBinary, bytes);
}
std::string pong(std::string_view bytes) {
    return frame(kPong, bytes);
}
std::string closing() {
    return frame(kClose, "\x03\xe8");  // 1000: it is over
}

Messages::State Messages::next(std::string& message) {
    for (;;) {
        // What was taken goes in one go, not a frame at a time.
        constexpr std::size_t kTaken = 1 << 20;
        if (at_ == bytes_.size() || at_ > kTaken)
            bytes_.erase(0, std::exchange(at_, 0));
        const std::string_view bytes = std::string_view(bytes_).substr(at_);
        const auto byte = [&](std::size_t index) {
            return static_cast<std::uint8_t>(bytes[index]);
        };
        if (bytes.size() < 2)
            return State::more;
        const auto operation = static_cast<Operation>(byte(0) & 15);
        const bool is_last = byte(0) & 0x80;
        const std::size_t wide = (byte(1) & 127) == 126 ? 2 : (byte(1) & 127) == 127 ? 8 : 0;
        if ((byte(0) & 0x70) || !(byte(1) & 0x80))
            return State::wrong;
        if (bytes.size() < 2 + wide + 4)
            return State::more;
        std::uint64_t size = wide ? 0 : byte(1) & 127;
        for (std::size_t index = 0; index < wide; ++index)
            size = size << 8 | byte(2 + index);
        const bool is_control = operation >= kClose;
        if (size > limit_ || parts_.size() + size > limit_ ||
            (is_control && (!is_last || size > 125)))
            return State::wrong;
        const std::size_t from = 2 + wide + 4;
        if (bytes.size() < from + size)
            return State::more;
        std::string whole(bytes.substr(from, size));
        for (std::size_t index = 0; index < whole.size(); ++index)
            whole[index] = static_cast<char>(whole[index] ^ bytes[2 + wide + index % 4]);
        at_ += from + size;
        switch (operation) {
            case kMore:
            case kText:
            case kBinary:
                parts_ += whole;
                if (!is_last)
                    continue;
                message = std::exchange(parts_, {});
                return State::message;
            case kPing:
                message = std::move(whole);
                return State::ping;
            case kPong:
                continue;
            case kClose:
                return State::closed;
            default:
                return State::wrong;
        }
    }
}

}  // namespace okweb::carrier::http
