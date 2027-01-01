// The page's machine as an app has it: what is said to the page, over connections that break.
import std;
import mcpplibs.mtest;
import openkal.web.carrier;

using namespace mcpplibs::mtest;
using namespace okweb::carrier;

namespace {

using namespace std::string_literals;

std::string from_page(int kind, std::uint32_t number, std::string_view rest = {}) {
    return static_cast<char>(kind) + wire::number(number) + std::string(rest);
}
std::string hello(std::initializer_list<std::uint32_t> terminals = {}) {
    std::string rest;
    for (const std::uint32_t terminal : terminals)
        rest += wire::number(terminal);
    return from_page(7, 0, rest);
}
std::string taken(std::uint32_t terminal, std::uint32_t bytes) {
    return from_page(5, terminal, wire::number(bytes) + wire::number(0));
}

using Said = std::vector<std::string>;

// What a terminal of the app shows, and how its program ended.
struct Screen {
    std::string text;
    std::optional<Machine::End> end;
    Machine::Shown shown() {
        return {.bytes = [this](std::string_view bytes) { text += bytes; },
                .over = [this](const Machine::End& how) { end = how; }};
    }
};

static UTest
    cases{"machine", [] {
              test("what is asked before there is a page waits for one") = [] {
                  Machine machine;
                  Screen screen;
                  const auto terminal = machine.start({.path = "/bin/sh",
                                                       .arguments = {"sh", "-i"},
                                                       .variables = {{"HOME", "/home"}},
                                                       .directory = "/home"},
                                                      {100, 30}, screen.shown());
                  machine.type(terminal, "ls\r");
                  machine.connected();
                  expect(machine.said().empty());
                  expect(machine.heard(hello()));
                  const Said said = machine.said();
                  expect(said.size() == 2 && said[1] == from_page(2, terminal, "ls\r"));
                  expect(said[0] ==
                         from_page(1, terminal,
                                   wire::text("/bin/sh") + wire::text("/home") + wire::number(2) +
                                       wire::text("sh") + wire::text("-i") + wire::number(1) +
                                       wire::text("HOME=/home") + "\x64\0\x1e\0"s));
                  expect(machine.heard(from_page(2, terminal, "a file")));
                  machine.took(terminal, 6);
                  expect(machine.said() == Said{taken(terminal, 6)});
                  expect(machine.heard(
                      from_page(4, terminal, "\0\7\0\0\0"s + wire::text("what went wrong"))));
                  expect(screen.text == "a file" && screen.end && screen.end->status == 7 &&
                         screen.end->how == Machine::End::How::by_itself &&
                         screen.end->why == "what went wrong");
              };
              test("a page that comes again is told how much there is of each terminal") = [] {
                  Machine machine;
                  Screen one, other;
                  const unsigned first = machine.connected();
                  machine.heard(hello());
                  const auto kept = machine.start({.path = "/a"}, {}, one.shown());
                  const auto lost = machine.start({.path = "/b"}, {}, other.shown());
                  machine.said();
                  machine.heard(from_page(2, kept, "0123456789"));
                  machine.took(kept, 4);
                  machine.lost(first);
                  machine.type(kept, "x");
                  expect(!machine.has(first) && machine.said().empty());
                  // The page has another terminal that nobody here knows, and lacks one.
                  const unsigned second = machine.connected();
                  expect(machine.heard(hello({kept, 77})));
                  const Said said = machine.said();
                  expect(said == Said{taken(kept, 10), from_page(4, 77), from_page(2, kept, "x")});
                  expect(!one.end && other.end && other.end->how == Machine::End::How::by_another);
                  // What was shown before is not counted again.
                  machine.took(kept, 6);
                  expect(machine.said().empty());
                  machine.heard(from_page(2, kept, "ab"));
                  machine.took(kept, 2);
                  expect(machine.said() == Said{taken(kept, 12)});
                  machine.lost(first);
                  expect(machine.has(second)) << "one that ended before is not this one";
              };
              test("secrets are asked for, and their absence is an error") = [] {
                  std::map<std::string, std::string, std::less<>> all;
                  Machine machine(
                      {.get = [&](std::string_view,
                                  std::string_view account) -> std::expected<std::string, int> {
                           const auto found = all.find(account);
                           if (found == all.end())
                               return std::unexpected(error::kNotFound);
                           return found->second;
                       },
                       .put =
                           [&](std::string_view, std::string_view account,
                               std::string_view secret) {
                               all.insert_or_assign(std::string(account), secret);
                               return 0;
                           },
                       .remove = {}});
                  machine.connected();
                  machine.heard(hello());
                  const std::string name = wire::text("service") + wire::text("account");
                  machine.heard(from_page(6, 1, "\0"s + name));
                  machine.heard(from_page(6, 2, "\1"s + name + "hush"));
                  machine.heard(from_page(6, 3, "\0"s + name));
                  machine.heard(from_page(6, 4, "\2"s + name));
                  expect(machine.said() == Said{from_page(6, 1, "\x09"), from_page(6, 2, "\0"s),
                                                from_page(6, 3, "\0hush"s),
                                                from_page(6, 4, "\x07")});
              };
              test("whatever a page says is taken or refused") = [] {
                  std::minstd_rand random(1);
                  const auto below = [&](std::uint32_t end) {
                      return static_cast<std::uint32_t>(random()) % end;
                  };
                  for (int times = 0; times < 20'000; ++times) {
                      Machine machine;
                      machine.connected();
                      machine.start({.path = "/a"}, {}, {});
                      for (int messages = 0; messages < 4; ++messages) {
                          std::string rest;
                          for (std::uint32_t size = below(24); size; --size)
                              rest += static_cast<char>(below(3) ? below(4) : below(256));
                          std::string message =
                              from_page(static_cast<int>(below(10)), below(3), rest);
                          message.resize(below(8) ? message.size() : below(6));
                          machine.heard(message);
                          machine.said();
                      }
                  }
              };
          }};

}  // namespace
