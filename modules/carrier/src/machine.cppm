// The machine in the page, as the app that has the page uses it (docs/spec/host.md).
export module openkal.web.carrier:machine;
import std;

export namespace okweb::carrier {

// A store of the user's secrets, each under the names of a service and an account. It asks nobody a
// question while a program waits. The errors are openkal's: `error::kNotFound' where there is none.
struct Secrets {
    std::function<std::expected<std::string, int>(std::string_view service,
                                                  std::string_view account)>
        get;
    // 0, or an error.
    std::function<int(std::string_view service, std::string_view account, std::string_view secret)>
        put;
    std::function<int(std::string_view service, std::string_view account)> remove;
};

// Its functions are called from any thread. What it is given to call is called on the server's.
class Machine {
public:
    using Terminal = std::uint32_t;

    struct Program {
        std::string path;
        std::vector<std::string> arguments;
        std::vector<std::pair<std::string, std::string>> variables;
        std::string directory = "/";
    };
    struct Size {
        std::uint16_t columns = 80;
        std::uint16_t rows = 24;
    };
    struct End {
        enum class How : std::uint8_t { by_itself, by_another, not_begun };
        How how = How::by_itself;
        int status = 0;
        std::string why;  // where something went wrong
    };
    struct Shown {
        // What the program writes: more comes once `took' was said of it.
        std::function<void(std::string_view bytes)> bytes;
        std::function<void(const End& end)> over;
    };

    // `noted' is told what programs do not say themselves, for whoever looks after the page.
    explicit Machine(Secrets secrets = {}, std::function<void(std::string_view)> noted = {});
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;
    ~Machine();

    // The page has it as soon as it is there.
    Terminal start(const Program& program, Size size, Shown shown);
    void type(Terminal terminal, std::string_view keys);
    void resize(Terminal terminal, Size size);
    void took(Terminal terminal, std::size_t bytes);
    void end(Terminal terminal);

    // Of the server that has it: `stirred' is called where there is something to say to the page.
    void serve(std::function<void()> stirred);
    // A page connected, and takes the place of one before; the number is that connection's.
    unsigned connected();
    void lost(unsigned page);
    bool has(unsigned page) const;
    // What the page said. False where that breaks the protocol.
    bool heard(std::string_view message);
    // What there is to say, a message each.
    std::vector<std::string> said();
private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace okweb::carrier
