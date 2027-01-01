// As much of HTTP/1.1 (RFC 9112) and of WebSocket (RFC 6455) as a page of this machine needs.
export module openkal.web.carrier:http;
import std;

export namespace okweb::carrier::http {

struct Request {
    std::string method;
    std::string path;                                        // without what follows `?'
    std::map<std::string, std::string, std::less<>> fields;  // their names in small letters
    std::string body;

    std::string_view field(std::string_view name) const;
};

// Requests in the bytes of a connection, one behind the other.
class Requests {
public:
    enum class State { more, request, wrong };

    void add(std::string_view bytes) {
        bytes_ += bytes;
    }
    State next(Request& request);
    // What follows the last request, where the connection becomes something else.
    std::string rest() {
        return std::exchange(bytes_, {});
    }
private:
    std::string bytes_;
};

struct Answer {
    int status = 200;
    std::string type = "text/plain; charset=utf-8";
    std::string body;
};
// Leads to another path of this server, for the asker's next requests too.
std::string moved_to(std::string_view path);
// The head of an answer with a body of that size. Every one is isolated, as shared memory needs.
std::string head(int status, std::string_view type, std::uint64_t size);
std::string_view type_of(std::string_view path);

// --- WebSocket
// ------------------------------------------------------------------------------------

bool asks_for_socket(const Request& request, std::string_view protocol);
std::string socket_head(const Request& request, std::string_view protocol);
// What the key of a request is answered with.
std::string accepted(std::string_view key);

// A whole message in one frame, from a server.
std::string message(std::string_view bytes);
std::string pong(std::string_view bytes);
std::string closing();

// Messages in the bytes of a connection, from a client: masked, and put together from their parts.
class Messages {
public:
    enum class State { more, message, ping, closed, wrong };

    explicit Messages(std::size_t limit) : limit_(limit) {}
    void add(std::string_view bytes) {
        bytes_ += bytes;
    }
    State next(std::string& message);
private:
    std::size_t limit_;
    std::size_t at_ = 0;  // what is before it was taken
    std::string bytes_;
    std::string parts_;
};

}  // namespace okweb::carrier::http
