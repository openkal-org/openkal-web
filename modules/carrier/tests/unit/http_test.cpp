// What a page's engine sends, whole and in pieces, and what nobody should.
import std;
import mcpplibs.mtest;
import openkal.web.carrier;

using namespace mcpplibs::mtest;
using namespace okweb::carrier;

namespace {

// A frame as a client sends it.
std::string masked(int operation, std::string_view bytes, bool is_last = true) {
    constexpr std::string_view kMask = "\x11\x22\x33\x44";
    std::string frame(1, static_cast<char>((is_last ? 0x80 : 0) | operation));
    if (bytes.size() < 126) {
        frame += static_cast<char>(0x80 | bytes.size());
    } else if (bytes.size() < 65536) {
        frame += static_cast<char>(0x80 | 126);
        frame += static_cast<char>(bytes.size() >> 8);
        frame += static_cast<char>(bytes.size());
    } else {
        frame += static_cast<char>(0x80 | 127);
        for (int shift = 56; shift >= 0; shift -= 8)
            frame += static_cast<char>(static_cast<std::uint64_t>(bytes.size()) >> shift);
    }
    frame += kMask;
    for (std::size_t index = 0; index < bytes.size(); ++index)
        frame += static_cast<char>(bytes[index] ^ kMask[index % 4]);
    return frame;
}

static UTest
    cases{"http", [] {
              test("requests come one behind the other, cut anywhere") = [] {
                  const std::string sent =
                      "GET /a?b=c HTTP/1.1\r\nHost: localhost\r\nX-Some:  two words \r\n\r\n"
                      "POST /report HTTP/1.1\r\ncontent-length: 5\r\n\r\nhello"
                      "GET / HTTP/1.1\r\n\r\n";
                  for (std::size_t cut = 0; cut <= sent.size(); ++cut) {
                      http::Requests requests;
                      std::vector<http::Request> all;
                      for (const std::string_view part : {std::string_view(sent).substr(0, cut),
                                                          std::string_view(sent).substr(cut)}) {
                          requests.add(part);
                          http::Request request;
                          while (requests.next(request) == http::Requests::State::request)
                              all.push_back(request);
                      }
                      expect(all.size() == 3) << cut;
                      expect(all[0].path == "/a" && all[0].field("x-some") == "two words");
                      expect(all[1].method == "POST" && all[1].body == "hello");
                      expect(all[2].path == "/" && all[2].body.empty());
                  }
              };
              test("what is no request is said to be none") = [] {
                  for (const std::string_view sent :
                       {"GET\r\n\r\n", "GET / FTP/1\r\n\r\n", "GET http://x/ HTTP/1.1\r\n\r\n",
                        "GET / HTTP/1.1\r\nno colon\r\n\r\n", "GET / HTTP/1.1\r\nA b: c\r\n\r\n",
                        "POST / HTTP/1.1\r\nContent-Length: 5x\r\n\r\n",
                        "POST / HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n",
                        "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"}) {
                      http::Requests requests;
                      requests.add(sent);
                      http::Request request;
                      expect(requests.next(request) == http::Requests::State::wrong) << sent;
                  }
                  http::Requests endless;
                  endless.add(std::string(20000, 'x'));
                  http::Request request;
                  expect(endless.next(request) == http::Requests::State::wrong);
              };
              test("the key of RFC 6455 is answered as it says") = [] {
                  expect(http::accepted("dGhlIHNhbXBsZSBub25jZQ==") ==
                         "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
              };
              test("messages come from their parts, cut anywhere, with others between") = [] {
                  std::string large(70000, '\0');
                  for (std::size_t index = 0; index < large.size(); ++index)
                      large[index] = static_cast<char>(index * 7);
                  const std::string sent = masked(2, "one", false) + masked(9, "are you there") +
                                           masked(0, " two") + masked(2, std::string(300, 'x')) +
                                           masked(2, large) + masked(8, "");
                  for (const std::size_t step : {1uz, 7uz, 4096uz, sent.size()}) {
                      http::Messages messages(1 << 20);
                      std::vector<std::string> all;
                      std::string pinged;
                      bool is_closed = false;
                      for (std::size_t at = 0; at < sent.size(); at += step) {
                          messages.add(std::string_view(sent).substr(at, step));
                          std::string message;
                          for (http::Messages::State state;
                               !is_closed &&
                               (state = messages.next(message)) != http::Messages::State::more;) {
                              expect(state != http::Messages::State::wrong);
                              if (state == http::Messages::State::ping)
                                  pinged = message;
                              is_closed = state == http::Messages::State::closed;
                              if (state == http::Messages::State::message)
                                  all.push_back(message);
                          }
                      }
                      expect(all.size() == 3 && all[0] == "one two" && all[1].size() == 300 &&
                             all[2] == large && pinged == "are you there" && is_closed)
                          << step;
                  }
              };
              test("a frame without a mask, one too long and a control in parts are refused") = [] {
                  for (const std::string& sent :
                       {std::string("\x82\x01x", 3), masked(2, std::string(200, 'x')),
                        masked(9, "", false), std::string("\xc2\x80", 2) + "1234"}) {
                      http::Messages messages(100);
                      messages.add(sent);
                      std::string message;
                      expect(messages.next(message) == http::Messages::State::wrong);
                  }
              };
          }};

}  // namespace
