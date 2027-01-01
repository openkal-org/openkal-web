// The files of the volume, asked for as a program asks.
import std;
import mcpplibs.mtest;
import openkal.web;

using namespace okweb;
using mcpplibs::mtest::UTest;

namespace {

Word address(const void* at) {
    return reinterpret_cast<Word>(at);
}

files::Name named(Word directory, std::string_view name) {
    return {directory, address(name.data()), static_cast<Word>(name.size())};
}

Word work() {
    Word directory = 0;
    char name[16];
    Size length = 0;
    Guard guard;
    files::preopen(guard, 0, address(&directory), address(name), sizeof name, address(&length));
    return directory;
}

}  // namespace

static UTest
    cases{"files", [] {
              using namespace mcpplibs::mtest;
              "a file that is written is read back"_test = [] {
                  const Word directory = work();
                  Word file = 0;
                  const std::string text = "what is kept";
                  {
                      Guard guard;
                      expect(files::open(guard, named(directory, "kept"),
                                         open::read | open::write | open::create,
                                         address(&file)) == kOk);
                      expect(files::write_at(guard, file, address(text.data()), 12, 70'000) == 12);
                      std::string back(12, ' ');
                      expect(files::read_at(guard, file, address(back.data()), 12, 70'000) == 12);
                      expect(back == text);
                      expect(files::read_at(guard, file, address(back.data()), 12, 5) == 12);
                      expect(back == std::string(12, '\0'));
                  }
              };

              "in a directory that was removed nothing is made, and what it had goes on"_test = [] {
                  const Word directory = work();
                  Word removed = 0;
                  Word file = 0;
                  Word none = 0;
                  std::string text(64, ' ');
                  constexpr Size kMake = open::read | open::write | open::create;
                  Guard guard;
                  expect(files::make_directory(guard, named(directory, "away")) == kOk);
                  expect(files::open_directory(guard, named(directory, "away"),
                                               address(&removed)) == kOk);
                  expect(files::open(guard, named(removed, "file"), kMake, address(&file)) == kOk);
                  expect(files::resolved_name(guard, named(removed, "."), address(text.data()),
                                              64) > 0);
                  expect(files::remove(guard, named(removed, "file")) == kOk);
                  expect(files::remove(guard, named(directory, "away")) == kOk);
                  expect(files::open(guard, named(removed, "other"), kMake, address(&none)) ==
                         kNotFound);
                  expect(files::make_directory(guard, named(removed, "other")) == kNotFound);
                  expect(files::link(guard, named(removed, "other"), address("to"), 2, 0) ==
                         kNotFound);
                  expect(files::resolved_name(guard, named(removed, "."), address(text.data()),
                                              64) == -kNotFound);
                  guard.process().handles.remove(Handle::directory, removed);
                  expect(files::write_at(guard, file, address("on"), 2, 0) == 2);
              };
          }};
