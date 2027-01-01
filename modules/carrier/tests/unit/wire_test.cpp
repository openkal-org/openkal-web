// Addresses as they are written, and frames that are cut short.
import std;
import mcpplibs.mtest;
import openkal.web.carrier;

using namespace mcpplibs::mtest;
using namespace okweb::carrier;

namespace {

static UTest cases{"wire", [] {
                       test("addresses are read as they are written") = [] {
                           const auto text = [](std::string_view given) {
                               const std::optional<Address> address = address_of(given);
                               return address ? text_of(*address) : "none";
                           };
                           expect(text("192.0.2.1") == "192.0.2.1");
                           expect(text("::1") == "0:0:0:0:0:0:0:1");
                           expect(text("2001:db8::a:1") == "2001:db8:0:0:0:0:a:1");
                           expect(text("fe80::1%eth0") == "fe80:0:0:0:0:0:0:1");
                           expect(text("::ffff:192.0.2.1") == "0:0:0:0:0:ffff:c000:201");
                           expect(text("1:2:3:4:5:6:7:8") == "1:2:3:4:5:6:7:8");
                           for (const std::string_view given :
                                {"", "1.2.3", "1.2.3.4.5", "1.2.3.256", "1.2..4", "01234.1.1.1",
                                 "1:2:3", "1:2:3:4:5:6:7:8:9", "::1::2", ":1", "12345::", "g::"})
                               expect(address_of(given) == std::nullopt) << given;
                       };
                       test("an address in a frame is read back, and one cut short is none") = [] {
                           for (const std::string_view given : {"192.0.2.1", "2001:db8::1"}) {
                               const Address address = *address_of(given, 50000);
                               const std::string bytes = wire::written(address);
                               std::string_view from = bytes;
                               expect(wire::take_address(from) == address && from.empty());
                               for (std::size_t size = 0; size < bytes.size(); ++size) {
                                   std::string_view part = std::string_view(bytes).substr(0, size);
                                   expect(wire::take_address(part) == std::nullopt) << size;
                               }
                           }
                       };
                       test("a frame has a kind there is, and a way") = [] {
                           const std::string sent =
                               wire::written(wire::Kind::bytes, 0x01020304, {"ab", "c"});
                           const std::optional<wire::Frame> frame = wire::read(sent);
                           expect(frame && frame->kind == wire::Kind::bytes &&
                                  frame->way == 0x01020304u && frame->rest == "abc");
                           expect(!wire::read(std::string_view(sent).substr(0, 4)));
                           expect(!wire::read(std::string_view("\0\0\0\0\0", 5)));
                           expect(!wire::read(std::string_view("\x08\0\0\0\0", 5)));
                       };
                       test(
                           "what is no address of the Internet is known, and not reached unless it "
                           "is allowed") = [] {
                           for (const std::string_view given :
                                {"1.1.1.1", "8.8.8.8", "100.63.255.255", "100.128.0.1",
                                 "172.15.0.1", "172.32.0.1", "192.167.1.1", "198.17.0.1",
                                 "198.20.0.1", "223.255.255.255", "2606:4700::1111", "2a00:1450::1",
                                 "2001:200::1"})
                               expect(is_public(*address_of(given))) << given;
                           for (const std::string_view given : {"0.0.0.0",
                                                                "10.0.0.1",
                                                                "100.64.0.1",
                                                                "127.0.0.1",
                                                                "169.254.169.254",
                                                                "172.16.0.1",
                                                                "172.31.255.255",
                                                                "192.0.2.53",
                                                                "192.168.1.1",
                                                                "198.18.0.1",
                                                                "198.19.255.255",
                                                                "203.0.113.9",
                                                                "224.0.0.251",
                                                                "255.255.255.255",
                                                                "::",
                                                                "::1",
                                                                "::ffff:192.168.1.1",
                                                                "::192.168.1.1",
                                                                "64:ff9b::c0a8:101",
                                                                "fc00::1",
                                                                "fe80::1",
                                                                "ff02::1",
                                                                "2001:db8::1",
                                                                "2001::1",
                                                                "2002:c0a8:101::1",
                                                                "3fff::1"})
                               expect(!is_public(*address_of(given))) << given;
                           const Reach usual;
                           expect(!usual.allowed(*address_of("192.168.1.1")) &&
                                  !usual.allowed(*address_of("127.0.0.1")) &&
                                  usual.allowed(*address_of("1.1.1.1")));
                       };
                       test("an address of this machine is known as its own") = [] {
                           for (const std::string_view given : {"127.0.0.1", "127.8.9.1", "0.0.0.0",
                                                                "::1", "::", "::ffff:127.0.0.1"})
                               expect(is_own(*address_of(given))) << given;
                           for (const std::string_view given :
                                {"192.0.2.1", "2001:db8::1", "::ffff:192.0.2.1"})
                               expect(!is_own(*address_of(given))) << given;
                       };
                   }};

}  // namespace
