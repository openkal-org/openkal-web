// A server for pages of this machine: files, questions the page asks whoever has it, and the
// network.
export module openkal.web.carrier:server;
import std;
import :http;
import :machine;
import :way;
import :wire;

export namespace okweb::carrier {

// A file as it is given out: its bytes, or where they are.
struct Content {
    std::string type;
    std::variant<std::string, std::filesystem::path> bytes;
};
// The files beneath a directory, by the names they have there; `/' is `index.html'.
std::function<std::optional<Content>(std::string_view path)> directory(std::filesystem::path root);

struct Options {
    // The port is part of the origin, by which an engine keeps what a page stores: a page that is
    // to find its files again has the same one each time. 0 is one that is free.
    std::uint16_t port = 0;
    // What every path begins with, a secret of whoever has the page. Empty: one is made.
    std::string word;
    // What is at a path, which begins with `/'.
    std::function<std::optional<Content>(std::string_view path)> content;
    // What the page asks by POST; without it there is nothing to ask. On the server's own thread.
    std::function<http::Answer(const http::Request& request)> asked;
    // Origins of pages beside this server's own, where another one stands before it.
    std::vector<std::string> origins;
    // What the page's programs reach; without it they have no network.
    std::optional<Reach> reach;
    // The page's machine, for an app that starts programs of it; one that outlives the server.
    Machine* machine = nullptr;
};

class Server {
public:
    // Listens on the loopback, or says why it cannot.
    static std::expected<Server, std::string> listen(Options options);
    Server(Server&&) noexcept;
    Server& operator=(Server&&) noexcept;
    ~Server();

    std::uint16_t port() const;
    // Of the page: `http://localhost:PORT/WORD/'.
    std::string address() const;
    // Serves until it is stopped, or cannot listen any more and says why.
    std::expected<void, std::string> run();

    // From any thread. `renew' listens again at the same port and leaves the connections there
    // were: a system that suspends an app, as iOS does, takes its sockets.
    void stop();
    void renew();
private:
    struct State;
    explicit Server(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}  // namespace okweb::carrier
