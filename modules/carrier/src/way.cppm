// The ways of one page to the network: connections and endpoints of datagrams, by their numbers.
export module openkal.web.carrier:way;
import std;
import :socket;
import :wire;

export namespace okweb::carrier {

// What a page reaches.
struct Reach {
    // Asked before a connection is begun and before each letter. A page asks for the address and
    // not for the name, so nothing comes behind this. Where nothing is given it is the Internet:
    // neither this machine nor what stands beside it, as a router.
    std::function<bool(const Address&)> allowed = reaches_internet;
    // Where the page has this system's loopback, whose own addresses are the page's; without it the
    // loopback is not reached.
    std::optional<Address> loopback_as;
    // How many ways a page has at one time. Each is a socket or two of the app's, which has files
    // to open as well.
    std::size_t most = 128;
};

class Ways {
public:
    // What is said is a whole message for the page.
    Ways(Reach reach, std::function<void(std::string)> say);

    // Takes a message of the page. False where it breaks the protocol.
    bool heard(std::string_view message);

    // What it waits for; nothing is read from the network while `holds_back' is set. The same are
    // given to `stirred' when something came of them.
    void watch(std::vector<Watched>& all, bool holds_back);
    void stirred(std::span<const Watched> all);
private:
    struct Connection {
        Socket socket;
        bool is_open = false;
        std::size_t room = wire::kWindow;  // so much may be sent to the page
        std::string out;                   // from the page, until the system takes it
        bool finishes = false;             // the page sends no more
        bool is_finished = false;          // nor does the other side
    };
    struct Endpoint {
        Socket four;
        Socket six;
    };
    struct Part {
        std::uint32_t way;
        std::uint8_t length;  // of an endpoint's addresses; 0 for a connection
    };

    // Where an address of the page leads, and where the page has one that a letter came from.
    std::optional<Address> reached(const Address& address) const;
    Address shown(const Address& address) const;
    bool open(std::uint32_t way, std::string_view rest);
    void send_letter(Endpoint& endpoint, std::string_view rest);
    void go_on(std::uint32_t way, Connection& connection, bool readable, bool writable);
    void take_letters(std::uint32_t way, Socket& socket);

    Reach reach_;
    std::function<void(std::string)> say_;
    std::vector<Address> name_servers_;
    std::map<std::uint32_t, Connection> connections_;
    std::map<std::uint32_t, Endpoint> endpoints_;
    std::vector<Part> watched_;
    std::vector<char> buffer_;
};

}  // namespace okweb::carrier
