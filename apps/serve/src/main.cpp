// openkal-web-serve: a directory as a page of this machine, with the network for its programs.
import std;
import mcpplibs.cmdline;
import openkal.web.carrier;

using namespace mcpplibs;
namespace carrier = okweb::carrier;

namespace {

constexpr int kHangUp = 1;  // SIGHUP
carrier::Server* serving = nullptr;

// Secrets for as long as this runs.
carrier::Secrets kept_here() {
    using Name = std::pair<std::string, std::string>;
    auto all = std::make_shared<std::map<Name, std::string>>();
    return {
        .get = [all](std::string_view service,
                     std::string_view account) -> std::expected<std::string, int> {
            const auto found = all->find(Name(service, account));
            if (found == all->end())
                return std::unexpected(carrier::error::kNotFound);
            return found->second;
        },
        .put =
            [all](std::string_view service, std::string_view account, std::string_view secret) {
                all->insert_or_assign(Name(service, account), std::string(secret));
                return 0;
            },
        .remove =
            [all](std::string_view service, std::string_view account) {
                return all->erase(Name(service, account)) ? 0 : carrier::error::kNotFound;
            },
    };
}

// Runs a program of the page's machine: it reads what is entered here, and is shown here.
void start(carrier::Machine& machine, std::vector<std::string> line,
           const std::vector<std::string>& settings) {
    carrier::Machine::Program program{.path = line.front(), .arguments = std::move(line)};
    for (const std::string& setting : settings) {
        const std::size_t equals = setting.find('=');
        program.variables.emplace_back(setting.substr(0, equals),
                                       equals == setting.npos ? "" : setting.substr(equals + 1));
        if (program.variables.back().first == "HOME")
            program.directory = program.variables.back().second;
    }
    static carrier::Machine::Terminal terminal = 0;
    terminal = machine.start(program, {},
                             {.bytes =
                                  [&machine](std::string_view bytes) {
                                      std::cout << bytes << std::flush;
                                      machine.took(terminal, bytes.size());
                                  },
                              .over =
                                  [](const carrier::Machine::End& end) {
                                      if (!end.why.empty())
                                          std::println(std::cerr, "openkal-web-serve: {}", end.why);
                                      std::cout << std::flush;
                                      std::_Exit(end.how == carrier::Machine::End::How::by_itself
                                                     ? end.status
                                                     : 126);
                                  }});
    std::thread([&machine] {
        for (std::string entered; std::getline(std::cin, entered);)
            machine.type(terminal, entered + "\r");
        constexpr std::string_view kEnd = "\x04";
        machine.type(terminal, kEnd);
    }).detach();
}

int refuse(std::string_view what) {
    std::println(std::cerr, "openkal-web-serve: {}", what);
    return 1;
}

int serve(const cmdline::ParsedArgs& given) {
    carrier::Options options;
    if (given.positional_count())
        options.content = carrier::directory(std::filesystem::path(given.positional(0)));
    if (const auto text = given.value("port")) {
        const auto [end, error] =
            std::from_chars(text->data(), text->data() + text->size(), options.port);
        if (error != std::errc{} || end != text->data() + text->size())
            return refuse(std::format("{} is no port", *text));
    }
    options.word = given.value("word").value_or("");
    options.origins = given.option_or_empty("origin").values;
    options.asked = [](const carrier::http::Request& request) {
        std::println("{}", request.body);
        std::fflush(nullptr);
        return carrier::http::Answer{};
    };
    if (const auto network = given.value("network")) {
        options.reach.emplace();
        if (*network != "internet")
            options.reach->allowed = [all = *network == "all"](const carrier::Address& address) {
                return all || !carrier::is_own(address);
            };
        if (const auto text = given.value("loopback-as")) {
            options.reach->loopback_as = carrier::address_of(*text);
            if (!options.reach->loopback_as || options.reach->loopback_as->length != 4)
                return refuse(std::format("{} is no address of four numbers", *text));
        }
    }
    static carrier::Machine machine(given.is_flag_set("secrets") ? kept_here() : carrier::Secrets{},
                                    [](std::string_view text) {
                                        std::println(std::cerr, "openkal-web-serve: {}", text);
                                    });
    options.machine = &machine;
    std::expected<carrier::Server, std::string> server =
        carrier::Server::listen(std::move(options));
    if (!server)
        return refuse(server.error());
    // It is asked to listen again, as an app does that was suspended.
    serving = &*server;
    std::signal(kHangUp, [](int) { serving->renew(); });
    std::println("{}", server->address());
    std::fflush(nullptr);
    if (const auto line = given.option_or_empty("run"); !line.values.empty())
        start(machine, line.values, given.option_or_empty("set").values);
    if (const std::expected<void, std::string> served = server->run(); !served)
        return refuse(served.error());
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    return cmdline::App("openkal-web-serve")
        .version("0.1.0")
        .description(
            "Serves a directory as a page of this machine, isolated as openkal-web needs it. "
            "Writes the page's address, and then what the page posts")
        .arg(cmdline::Arg("directory").help("What the page is made of; `/' is its index.html"))
        .option(cmdline::Option("port").takes_value().value_name("N").help(
            "The port, which is part of the origin a page's files are kept by; else one that is "
            "free"))
        .option(cmdline::Option("word").takes_value().value_name("WORD").help(
            "What the address has behind the port, a secret; else one is made at each start"))
        .option(
            cmdline::Option("network")
                .takes_value()
                .values({"internet", "others", "all"})
                .help("The page's programs reach the `internet'; or `others' as well, those of the "
                      "local network; or `all', this machine too"))
        .option(cmdline::Option("loopback-as")
                    .takes_value()
                    .value_name("ADDRESS")
                    .help("They reach this machine's loopback at that address, as at 192.0.2.1"))
        .option(cmdline::Option("origin").takes_value().multiple(true).value_name("ORIGIN").help(
            "Another origin whose page may ask, where a server stands before this one"))
        .option(cmdline::Option("run").takes_value().multiple(true).value_name("PROGRAM").help(
            "A program of the page's machine, which is run here; and each of its arguments again"))
        .option(cmdline::Option("secrets").help(
            "Keeps secrets for the page's programs, as long as this runs"))
        .option(cmdline::Option("set")
                    .takes_value()
                    .multiple(true)
                    .value_name("NAME=VALUE")
                    .help("A variable of that program; HOME is where it begins"))
        .action([](const cmdline::ParsedArgs& given) { return serve(given); })
        .run(argc, argv);
}
