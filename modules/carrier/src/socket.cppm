// Sockets of the system this runs on. None of these waits but `wait'.
export module openkal.web.carrier:socket;
import std;
import :wire;

export namespace okweb::carrier {

// Errors as openkal numbers them.
namespace error {
inline constexpr int kIo = 3;
inline constexpr int kNoSpace = 5;
inline constexpr int kPermission = 6;
inline constexpr int kNotSupported = 7;
inline constexpr int kNotFound = 9;
}  // namespace error

struct Moved {
    enum class State { some, later, over, broken } state;
    std::size_t size = 0;
};

class Socket {
public:
    Socket() = default;
    explicit Socket(int descriptor) : descriptor_(descriptor) {}
    Socket(Socket&& other) noexcept : descriptor_(std::exchange(other.descriptor_, -1)) {}
    Socket& operator=(Socket&& other) noexcept {
        std::swap(descriptor_, other.descriptor_);
        return *this;
    }
    ~Socket();

    explicit operator bool() const {
        return descriptor_ >= 0;
    }
    int descriptor() const {
        return descriptor_;
    }

    Moved read(std::span<char> to);
    Moved write(std::string_view from);
    // No more is written.
    void finish();
    Moved read_letter(std::span<char> to, Address& from);
    void write_letter(std::string_view letter, const Address& to);

    std::optional<Socket> accept();
    // What became of a connection that was begun: nothing, or an error.
    int refusal();
    Address local();
private:
    int descriptor_ = -1;
};

// On the loopback alone; port 0 is one that is free.
std::expected<Socket, int> listen(std::uint16_t port);
// Begun; it is there, or refused, when it can be written to.
std::expected<Socket, int> connect(const Address& to);
// For letters to addresses of one length.
std::expected<Socket, int> letters(std::uint8_t length);

// Those this system asks itself.
std::vector<Address> name_servers();
// Whether an address is this machine's, or stands for it.
bool is_own(const Address& address);
// The Internet, and no part of it that is this machine.
bool reaches_internet(const Address& address);

struct Watched {
    int descriptor;
    bool reads;
    bool writes;
    bool readable = false;
    bool writable = false;
};
void wait(std::span<Watched> all);

// Has whoever waits go on; from any thread.
class Bell {
public:
    Bell();
    void ring();
    void silence();
    int descriptor() const {
        return heard_.descriptor();
    }
private:
    Socket heard_;
    Socket rung_;
};

}  // namespace okweb::carrier
