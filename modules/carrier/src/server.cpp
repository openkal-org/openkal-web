module openkal.web.carrier;
import std;
import :http;
import :machine;
import :server;
import :socket;
import :way;
import :wire;

using namespace std::string_view_literals;

namespace okweb::carrier {

namespace {

constexpr std::size_t kSome = 256 << 10;
// What waits to be sent to one page before no more is read for it.
constexpr std::size_t kFull = 4 << 20;
constexpr std::size_t kClients = 64;
// One message of the page: a window of bytes, or the longest letter.
constexpr std::size_t kMessage = wire::kWindow + 64;
constexpr std::string_view kHost = "openkal-host";

std::string secret() {
    std::random_device random;
    std::string word;
    for (int index = 0; index < 4; ++index)
        word += std::format("{:08x}", static_cast<std::uint32_t>(random()));
    return word;
}

// One connection of the page's engine: requests one behind the other, or the page's WebSocket.
class Client {
public:
    Client(Socket socket, const Options& options, std::uint16_t port)
        : options_(&options), port_(port), socket_(std::move(socket)), buffer_(kSome) {}
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() {
        if (machine_)
            machine_->lost(page_);
    }

    // False when it is over.
    bool is_there() const {
        return is_there_;
    }

    void watch(std::vector<Watched>& all) {
        const bool is_full = out_.size() >= kFull;
        if (machine_ && !is_full && machine_->has(page_))
            for (const std::string& message : machine_->said())
                out_ += http::message(message);
        // What follows a file that is under way waits in the system.
        const bool reads = !is_full && !is_last_ && file_left_.empty();
        first_ = all.size();
        all.push_back({socket_.descriptor(), reads, !out_.empty() || !file_left_.empty()});
        if (ways_)
            ways_->watch(all, is_full);
        count_ = all.size() - first_;
    }

    void stirred(std::span<const Watched> all) {
        const std::span<const Watched> own = all.subspan(first_, count_);
        if (ways_)
            ways_->stirred(own.subspan(1));
        if (own[0].readable)
            read();
        if (is_there_ && (own[0].writable || !out_.empty()))
            write();
    }
private:
    void read() {
        const Moved moved = socket_.read(buffer_);
        if (moved.state == Moved::State::later)
            return;
        if (moved.state != Moved::State::some) {
            is_there_ = false;
            return;
        }
        const std::string_view bytes(buffer_.data(), moved.size);
        if (is_socket())
            messages_.add(bytes);
        else
            requests_.add(bytes);
        go_on();
    }

    void go_on() {
        // The next request waits until a file that is under way was sent.
        while (!is_socket() && !is_last_ && file_left_.empty()) {
            http::Request request;
            const http::Requests::State state = requests_.next(request);
            if (state == http::Requests::State::more)
                return;
            if (state == http::Requests::State::wrong) {
                give({.status = 400, .body = "no request of a page\n"});
                is_last_ = true;
                return;
            }
            answer(request);
        }
        // Another page took this one's place.
        if (machine_ && !machine_->has(page_))
            is_there_ = false;
        while (is_socket() && !is_last_ && is_there_) {
            std::string message;
            switch (messages_.next(message)) {
                case http::Messages::State::more:
                    return;
                case http::Messages::State::message:
                    if (machine_ ? machine_->heard(message) : ways_->heard(message))
                        continue;
                    break;
                case http::Messages::State::ping:
                    out_ += http::pong(message);
                    continue;
                case http::Messages::State::closed:
                case http::Messages::State::wrong:
                    break;
            }
            // It ends, by the page's wish or since what it says makes no sense.
            out_ += http::closing();
            is_last_ = true;
        }
    }

    void give(const http::Answer& answer) {
        out_ += http::head(answer.status, answer.type, answer.body.size()) + answer.body;
    }

    // Whether it is a page of this server that asks. Every engine says whose page it is; what says
    // nothing is no page, and knows the word.
    bool is_own(const http::Request& request) const {
        const std::string_view origin = request.field("origin");
        return origin.empty() || origin == std::format("http://localhost:{}", port_) ||
               origin == std::format("http://127.0.0.1:{}", port_) ||
               std::ranges::contains(options_->origins, origin);
    }

    void answer(const http::Request& request) {
        const std::string within = "/" + options_->word;
        const std::string_view path = std::string_view(request.path);
        // The page's own names are beside it, which they are only behind the last stroke.
        if (path == within) {
            out_ += http::moved_to(within + "/");
            return;
        }
        if (!path.starts_with(within) || !path.substr(within.size()).starts_with('/'))
            return give({.status = 404, .body = "there is nothing here\n"});
        const std::string_view asked = path.substr(within.size());
        if (asked == "/network" && options_->reach &&
            http::asks_for_socket(request, wire::kProtocol) && is_own(request)) {
            out_ += http::socket_head(request, wire::kProtocol);
            messages_.add(requests_.rest());
            ways_.emplace(*options_->reach,
                          [this](std::string message) { out_ += http::message(message); });
            return;
        }
        if (asked == "/host" && options_->machine && http::asks_for_socket(request, kHost) &&
            is_own(request)) {
            out_ += http::socket_head(request, kHost);
            messages_.add(requests_.rest());
            machine_ = options_->machine;
            page_ = machine_->connected();
            return;
        }
        if (request.method == "POST" && options_->asked && is_own(request)) {
            http::Request inner = request;
            inner.path = asked;
            return give(options_->asked(inner));
        }
        if (request.method != "GET" && request.method != "HEAD")
            return give({.status = 405, .body = "a page asks for files here\n"});
        const std::optional<Content> content =
            options_->content ? options_->content(asked) : std::nullopt;
        if (!content)
            return give({.status = 404, .body = "there is nothing here\n"});
        if (const std::string* const bytes = std::get_if<std::string>(&content->bytes)) {
            out_ += http::head(200, content->type, bytes->size());
            if (request.method == "GET")
                out_ += *bytes;
            return;
        }
        const std::filesystem::path& place = std::get<std::filesystem::path>(content->bytes);
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(place, error);
        file_ = std::ifstream(place, std::ios::binary);
        if (error || !file_)
            return give({.status = 404, .body = "there is nothing here\n"});
        out_ += http::head(200, content->type, size);
        if (request.method == "GET" && size)
            file_left_ = Left{size};
    }

    void write() {
        // Some of a file at a time, as the page takes it.
        while (!file_left_.empty() && out_.size() < kSome) {
            const std::size_t some =
                static_cast<std::size_t>(std::min<std::uintmax_t>(file_left_.size, buffer_.size()));
            if (!file_.read(buffer_.data(), static_cast<std::streamsize>(some))) {
                // It became shorter; what was said of its length holds no more.
                is_there_ = false;
                return;
            }
            out_.append(buffer_.data(), some);
            file_left_.size -= some;
        }
        const Moved moved = socket_.write(std::string_view(out_).substr(sent_));
        if (moved.state == Moved::State::broken) {
            is_there_ = false;
            return;
        }
        sent_ += moved.size;
        if (sent_ == out_.size() || sent_ >= kSome)
            out_.erase(0, std::exchange(sent_, 0));
        if (is_last_ && out_.empty())
            is_there_ = false;
        else if (file_left_.empty())
            go_on();
    }

    // It was a request, and is a WebSocket from there on.
    bool is_socket() const {
        return ways_ || machine_;
    }

    struct Left {
        std::uintmax_t size = 0;
        bool empty() const {
            return size == 0;
        }
    };

    const Options* options_;
    std::uint16_t port_;
    Socket socket_;
    std::vector<char> buffer_;
    bool is_there_ = true;
    bool is_last_ = false;  // it ends when what is in `out_' was sent
    http::Requests requests_;
    http::Messages messages_{kMessage};
    std::optional<Ways> ways_;
    Machine* machine_ = nullptr;
    unsigned page_ = 0;
    std::string out_;
    std::size_t sent_ = 0;
    std::ifstream file_;
    Left file_left_;
    std::size_t first_ = 0;
    std::size_t count_ = 0;
};

}  // namespace

struct Server::State {
    ~State() {
        if (options.machine)
            options.machine->serve({});
    }
    Options options;
    Socket listener;
    std::uint16_t port = 0;
    Bell bell;
    std::atomic<bool> stops = false;
    std::atomic<bool> renews = false;
};

Server::Server(std::unique_ptr<State> state) : state_(std::move(state)) {}
Server::Server(Server&&) noexcept = default;
Server& Server::operator=(Server&&) noexcept = default;
Server::~Server() = default;

std::expected<Server, std::string> Server::listen(Options options) {
    if (options.word.empty())
        options.word = secret();
    std::expected<Socket, int> listener = carrier::listen(options.port);
    if (!listener)
        return std::unexpected(std::format("port {} of this machine is taken", options.port));
    auto state = std::make_unique<State>();
    state->options = std::move(options);
    state->port = listener->local().port;
    state->listener = std::move(*listener);
    if (state->options.machine)
        state->options.machine->serve([bell = &state->bell] { bell->ring(); });
    return Server(std::move(state));
}

std::uint16_t Server::port() const {
    return state_->port;
}

std::string Server::address() const {
    return std::format("http://localhost:{}/{}/", state_->port, state_->options.word);
}

std::expected<void, std::string> Server::run() {
    State& own = *state_;
    std::list<Client> clients;
    std::vector<Watched> all;
    while (!own.stops) {
        if (own.renews.exchange(false)) {
            own.listener = {};
            std::expected<Socket, int> again = carrier::listen(own.port);
            if (!again)
                return std::unexpected(std::format("port {} of this machine is taken", own.port));
            own.listener = std::move(*again);
            clients.clear();  // last: whoever sees the end of a connection finds a server again
        }
        all.clear();
        all.push_back({own.bell.descriptor(), true, false});
        all.push_back({own.listener.descriptor(), clients.size() < kClients, false});
        for (Client& client : clients)
            client.watch(all);
        wait(all);
        if (all[0].readable)
            own.bell.silence();
        for (Client& client : clients)
            client.stirred(all);
        std::erase_if(clients, [](const Client& client) { return !client.is_there(); });
        if (all[1].readable)
            if (std::optional<Socket> socket = own.listener.accept())
                clients.emplace_back(std::move(*socket), own.options, own.port);
    }
    return {};
}

void Server::stop() {
    state_->stops = true;
    state_->bell.ring();
}

void Server::renew() {
    state_->renews = true;
    state_->bell.ring();
}

std::function<std::optional<Content>(std::string_view path)> directory(std::filesystem::path root) {
    return [root = std::move(root)](std::string_view path) -> std::optional<Content> {
        if (path == "/")
            path = "/index.html";
        // Names as they are: none that leads out, and nothing that would have to be read otherwise.
        for (const auto part : std::views::split(path.substr(1), '/')) {
            const std::string_view name(part);
            if (name.empty() || name.starts_with('.') || name.find_first_of("\\%\0"sv) != name.npos)
                return std::nullopt;
        }
        const std::filesystem::path place = root / path.substr(1);
        std::error_code error;
        if (!std::filesystem::is_regular_file(place, error))
            return std::nullopt;
        return Content{std::string(http::type_of(path)), place};
    };
}

}  // namespace okweb::carrier
