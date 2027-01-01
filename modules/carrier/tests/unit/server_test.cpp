// A server on this machine, asked as an engine asks and as nobody should.
import std;
import mcpplibs.mtest;
import openkal.web.carrier;

using namespace mcpplibs::mtest;
using namespace okweb::carrier;

namespace {

// A connection that waits, for at most a few seconds.
class Asking {
public:
    explicit Asking(std::uint16_t port) {
        std::expected<Socket, int> socket =
            connect({.bytes = {127, 0, 0, 1}, .length = 4, .port = port});
        if (socket)
            socket_ = std::move(*socket);
        await(false);
    }
    void send(std::string_view bytes) {
        while (!bytes.empty() && await(false)) {
            const Moved moved = socket_.write(bytes);
            if (moved.state == Moved::State::broken)
                return;
            bytes.remove_prefix(moved.size);
        }
    }
    // Until there are so many bytes, or no more come.
    const std::string& read(std::size_t size) {
        std::array<char, 65536> some;
        while (got.size() < size && await(true)) {
            const Moved moved = socket_.read(some);
            if (moved.state == Moved::State::over || moved.state == Moved::State::broken)
                break;
            got.append(some.data(), moved.size);
        }
        return got;
    }
    // A head, and as much behind it as it says.
    std::string answer() {
        while (!got.contains("\r\n\r\n")) {
            const std::size_t before = got.size();
            if (read(before + 1).size() == before)
                return got;
        }
        const std::size_t head = got.find("\r\n\r\n") + 4;
        constexpr std::string_view kLength = "Content-Length: ";
        std::size_t size = 0;
        if (const std::size_t at = got.find(kLength); at < head)
            std::from_chars(got.data() + at + kLength.size(), got.data() + head, size);
        read(head + size);
        std::string whole = got.substr(0, head + size);
        got.erase(0, whole.size());
        return whole;
    }
    std::string got;
private:
    bool await(bool reads) {
        // `wait' has no end of its own: the test's own limit is it.
        std::array<Watched, 1> all{{{socket_.descriptor(), reads, !reads}}};
        wait(all);
        return all[0].readable || all[0].writable;
    }
    Socket socket_;
};

struct Serving {
    explicit Serving(Options options) : server(*Server::listen(std::move(options))) {
        thread = std::jthread([this] { served = server.run(); });
    }
    ~Serving() {
        server.stop();
    }
    std::string ask(std::string_view request) {
        Asking asking(server.port());
        asking.send(request);
        return asking.answer();
    }
    Server server;
    std::expected<void, std::string> served;
    std::jthread thread;
};

std::filesystem::path scratch() {
    const std::filesystem::path place = std::filesystem::temp_directory_path() /
                                        std::format("carrier-{:x}", std::random_device{}());
    std::filesystem::create_directories(place / "page" / "within");
    const auto write = [](const std::filesystem::path& path, std::string_view bytes) {
        std::ofstream(path, std::ios::binary) << bytes;
    };
    write(place / "secret", "not for the page");
    write(place / "page" / "index.html", "<!doctype html>");
    write(place / "page" / ".hidden", "not for the page");
    write(place / "page" / "within" / "a.wasm", std::string("\0asm", 4));
    std::string large(3'000'000, '\0');
    for (std::size_t index = 0; index < large.size(); ++index)
        large[index] = static_cast<char>(index * 31 >> 3);
    write(place / "page" / "large", large);
    return place;
}

std::string socket_request(std::string_view word, std::string_view origin) {
    return std::format("GET /{}/network HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
                       "Connection: keep-alive, Upgrade\r\nSec-WebSocket-Version: 13\r\n"
                       "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                       "Sec-WebSocket-Protocol: openkal-carrier\r\nOrigin: {}\r\n\r\n",
                       word, origin);
}

// A frame of a client whose mask is zero.
std::string sent(std::string_view bytes) {
    return std::string("\x82", 1) + static_cast<char>(0x80 | bytes.size()) + std::string(4, '\0') +
           std::string(bytes);
}

static UTest
    cases{"server", [] {
              const auto place = std::make_shared<std::filesystem::path>(scratch());

              test("a page has its files, isolated") = [=] {
                  Serving serving({.word = "word", .content = directory(*place / "page")});
                  const std::string page = serving.ask("GET /word/ HTTP/1.1\r\n\r\n");
                  expect(page.starts_with("HTTP/1.1 200 ") && page.ends_with("<!doctype html>"));
                  expect(page.contains("Cross-Origin-Opener-Policy: same-origin\r\n") &&
                         page.contains("Cross-Origin-Embedder-Policy: require-corp\r\n"));
                  expect(
                      serving.ask("GET /word HTTP/1.1\r\n\r\n").contains("Location: /word/\r\n"));
                  expect(serving.ask("GET /word/within/a.wasm HTTP/1.1\r\n\r\n")
                             .contains("application/wasm"));
                  // Of a file that is only asked about there is the head, and the next answer
                  // behind it.
                  Asking asking(serving.server.port());
                  asking.send("HEAD /word/large HTTP/1.1\r\n\r\nGET /word/no HTTP/1.1\r\n\r\n");
                  while (!asking.got.contains("there is nothing here"))
                      asking.read(asking.got.size() + 1);
                  expect(asking.got.contains("Content-Length: 3000000\r\n"));
              };
              test("a page has no more ways at a time than it is given") = [] {
                  Socket listener = std::move(*listen(0));
                  const Address there{.bytes = {127, 0, 0, 1}, .port = listener.local().port};
                  std::vector<std::string> said;
                  Ways ways({.allowed = [](const Address&) { return true; }, .most = 2},
                            [&](std::string message) { said.push_back(std::move(message)); });
                  const auto open = [&](std::uint32_t way, char sort) {
                      return ways.heard(
                          wire::written(wire::Kind::open, way, {{&sort, 1}, wire::written(there)}));
                  };
                  expect(open(1, 0) && open(2, 1));
                  expect(said.size() == 1u);  // hello
                  expect(open(3, 0) && open(4, 1));
                  expect(said.size() == 2u && said[1][5] == error::kNoSpace);
                  expect(ways.heard(wire::written(wire::Kind::close, 2, {})));
                  expect(open(5, 0));
                  expect(said.size() == 2u);
              };
              test("a large file comes whole, and the next request behind it is answered") = [=] {
                  Serving serving({.word = "word", .content = directory(*place / "page")});
                  Asking asking(serving.server.port());
                  asking.send("GET /word/large HTTP/1.1\r\n\r\nGET /word/ HTTP/1.1\r\n\r\n");
                  const std::string large = asking.answer();
                  const std::string_view bytes =
                      std::string_view(large).substr(large.find("\r\n\r\n") + 4);
                  bool is_same = bytes.size() == 3'000'000;
                  for (std::size_t index = 0; is_same && index < bytes.size(); ++index)
                      is_same = bytes[index] == static_cast<char>(index * 31 >> 3);
                  expect(is_same) << bytes.size();
                  const std::string page = asking.answer();
                  expect(page.ends_with("<!doctype html>")) << page;
              };
              test("nothing is given out beside the page's own files, and not without the word") =
                  [=] {
                      Serving serving({.word = "word", .content = directory(*place / "page")});
                      for (const std::string_view path :
                           {"/", "/index.html", "/wor/", "/words", "/wordy/index.html",
                            "/word/../secret", "/word/within/../../secret", "/word//etc/passwd",
                            "/word/%2e%2e/secret", "/word/.hidden", "/word/within", "/word/no"}) {
                          const std::string answer =
                              serving.ask(std::format("GET {} HTTP/1.1\r\n\r\n", path));
                          expect(answer.starts_with("HTTP/1.1 404 ")) << path << answer;
                      }
                      expect(serving.ask("DELETE /word/large HTTP/1.1\r\n\r\n")
                                 .starts_with("HTTP/1.1 405 "));
                      expect(serving.ask("nonsense\r\n\r\n").starts_with("HTTP/1.1 400 "));
                  };
              test("a word is made where none is given, and each time another") = [] {
                  const std::expected<Server, std::string> one = Server::listen({});
                  const std::expected<Server, std::string> other = Server::listen({});
                  expect(one && other && one->address() != other->address());
                  expect(one->address().size() > 32u);
                  expect(!Server::listen({.port = one->port()})) << "a port has one server";
              };
              test("what a page posts is asked, and only of a page of this server") = [] {
                  std::string heard;
                  Serving serving({.word = "word", .asked = [&](const http::Request& request) {
                                       heard = request.path + " " + request.body;
                                       return http::Answer{.body = "answer"};
                                   }});
                  const auto post = [&](std::string_view origin) {
                      return serving.ask(std::format("POST /word/say HTTP/1.1\r\nOrigin: {}\r\n"
                                                     "Content-Length: 5\r\n\r\nhello",
                                                     origin));
                  };
                  expect(post("https://elsewhere.example").starts_with("HTTP/1.1 405 ") &&
                         heard.empty());
                  expect(post(std::format("http://localhost:{}", serving.server.port()))
                             .ends_with("answer"));
                  expect(heard == "/say hello");
              };
              test("the network is carried to for this page alone, and no further than it may "
                   "reach") = [] {
                  std::vector<Address> asked;
                  Serving serving(
                      {.word = "word", .reach = Reach{.allowed = [&](const Address& address) {
                                           asked.push_back(address);
                                           return false;
                                       }}});
                  const std::string own = std::format("http://localhost:{}", serving.server.port());
                  expect(serving.ask(socket_request("word", "https://elsewhere.example"))
                             .starts_with("HTTP/1.1 404 "));
                  expect(serving.ask(socket_request("wrong", own)).starts_with("HTTP/1.1 404 "));
                  Asking asking(serving.server.port());
                  asking.send(socket_request("word", own));
                  const std::string head = asking.answer();
                  expect(head.starts_with("HTTP/1.1 101 ") &&
                         head.contains("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"));
                  const Address to = *address_of("198.51.100.7", 80);
                  asking.send(sent(wire::written(wire::Kind::open, 5,
                                                 {std::string_view("\0", 1), wire::written(to)})));
                  // Hello came first; then the answer: a frame of 2 and 5, the error and an address
                  // of 7.
                  const std::size_t hello = 2 + static_cast<std::uint8_t>(asking.read(2)[1]);
                  const std::string refused = asking.read(hello + 2 + 5 + 1 + 7).substr(hello + 2);
                  expect(refused.size() == 13u &&
                         refused.substr(0, 5) == std::string("\x01\x05\0\0\0", 5) &&
                         refused[5] == error::kPermission);
                  expect(asked == std::vector{to});
                  asking.got.clear();
                  asking.send(sent(wire::written(wire::Kind::hello, 0, {})));
                  expect(asking.read(4) == "\x88\x02\x03\xe8") << "what makes no sense ends it";
                  expect(asking.read(5).size() == 4u);
              };
              test("it listens again at the same place when its sockets were taken") = [=] {
                  Serving serving({.word = "word", .content = directory(*place / "page")});
                  Asking before(serving.server.port());
                  before.send("GET /word/ HTTP/1.1\r\n\r\n");
                  expect(before.answer().ends_with("<!doctype html>"));
                  serving.server.renew();
                  expect(before.read(1).empty()) << "what was there is over";
                  expect(serving.ask("GET /word/ HTTP/1.1\r\n\r\n").ends_with("<!doctype html>"));
              };
              test("the files of the test are taken away") = [=] {
                  std::error_code error;
                  std::filesystem::remove_all(*place, error);
                  expect(!error);
              };
          }};

}  // namespace
