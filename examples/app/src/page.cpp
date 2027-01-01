#include "page.h"
import std;
import openkal.web.carrier;

namespace carrier = okweb::carrier;

namespace {

// The page's files are kept by its origin, of which the port is a part: it is the same each time.
constexpr std::uint16_t kPort = 41890;

struct Page {
    carrier::Server server;
    std::string address;
};
Page* page = nullptr;

}  // namespace

const char* page_begin(const char* directory, const char** why) {
    static std::string reason;
    carrier::Options options;
    options.port = kPort;
    options.content = carrier::directory(directory);
    options.reach = carrier::Reach{.allowed = [](const carrier::Address&) { return true; }};
    options.asked = [](const carrier::http::Request& request) {
        std::println("{}", request.body);
        std::fflush(nullptr);
        return carrier::http::Answer{};
    };
    std::expected<carrier::Server, std::string> server =
        carrier::Server::listen(std::move(options));
    if (!server) {
        reason = server.error();
        *why = reason.c_str();
        return nullptr;
    }
    const std::string address = server->address();
    page = new Page{std::move(*server), address};
    std::thread([] {
        // It ends when the port was taken by another while the app was suspended; the next `renew'
        // finds nobody, and the page says that its network is away.
        if (const std::expected<void, std::string> served = page->server.run(); !served)
            std::println(std::cerr, "{}", served.error());
    }).detach();
    return page->address.c_str();
}

void page_renew() {
    if (page)
        page->server.renew();
}
