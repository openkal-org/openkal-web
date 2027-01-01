// The volume that is kept: whatever moment the writing is cut off at, what is read again is the
// volume as it was at one moment, the last that was finished or the one that was being written.
import std;
import mcpplibs.mtest;
import openkal.web;

using namespace okweb;
using mcpplibs::mtest::UTest;

namespace {

using Bytes = std::vector<std::byte>;

// A medium in memory that remembers all that was done to it, in order.
class Recorded final : public host::Medium {
public:
    enum class Kind { resize, write, flush };
    struct Done {
        Kind kind;
        Size at = 0;
        Bytes bytes;
    };
    explicit Recorded(Bytes begin = {}) : now(std::move(begin)) {}

    Size size() override {
        return now.size();
    }
    bool resize(Size size) override {
        if (size > room)
            return false;
        now.resize(size);
        done.push_back({Kind::resize, size, {}});
        return true;
    }
    bool read(Size at, std::span<std::byte> to) override {
        if (at + to.size() > now.size())
            return false;
        std::copy_n(now.data() + at, to.size(), to.data());
        ++reads;
        return true;
    }
    bool write(Size at, std::span<const std::byte> from) override {
        if (at + from.size() > now.size())
            return false;
        std::ranges::copy(from, now.begin() + static_cast<std::ptrdiff_t>(at));
        done.push_back({Kind::write, at, Bytes(from.begin(), from.end())});
        return true;
    }
    bool flush() override {
        done.push_back({Kind::flush, 0, {}});
        return !fails;
    }

    Bytes now;
    std::vector<Done> done;
    Size room = Size{1} << 40;
    Size reads = 0;
    bool fails = false;
};

void reopen(host::Medium& medium, int expected = kOk) {
    store().close();
    volume().clear();
    mcpplibs::mtest::expect(store().open(medium, Size{1} << 30, false) == expected);
}

// A file as the page puts it there, and as it reads it.
int put(std::string_view path, std::string_view bytes, bool executable = false) {
    const unsigned file = page::new_file(executable);
    int error = page::add_to_file(file, {bytes.data(), bytes.size()});
    if (!error)
        error = page::name_file(file, {path.data(), path.size()});
    page::close_file(file);
    return error;
}
std::string contents(std::string_view path) {
    const int file = page::open_file({path.data(), path.size()});
    if (file < 0)
        return "nothing";
    std::string bytes(page::length_of(static_cast<unsigned>(file)), ' ');
    if (page::read_file(static_cast<unsigned>(file), 0, bytes.data(), bytes.size()) !=
        static_cast<Word>(bytes.size()))
        bytes = "an error";
    page::close_file(static_cast<unsigned>(file));
    return bytes;
}

void commit(int expected = kOk) {
    const int error = store().commit();
    mcpplibs::mtest::expect(error == expected) << "error" << error;
}

// All there is to see of the volume, as a text.
std::string told(Directory& directory, const std::string& path = "") {
    std::string all;
    for (const auto& [name, node] : directory.all()) {
        all += std::format("{}/{} {} {}{} {}", path, name, node->kind, int{node->writable},
                           int{node->executable}, node->modified);
        if (node->kind == kind::file) {
            Contents& contents = node.as<File>()->contents;
            Bytes bytes(contents.size());
            mcpplibs::mtest::expect(contents.read(0, bytes) == kOk);
            const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            all += std::format(" {} {:x}", bytes.size(), std::hash<std::string_view>{}(text));
        } else if (node->kind == kind::link) {
            all += " " + node.as<Link>()->target;
        }
        all += '\n';
        if (node->kind == kind::directory)
            all += told(*node.as<Directory>(), path + "/" + name);
    }
    return all;
}

// Work on a volume, of every kind there is, as chance has it.
class Work {
public:
    explicit Work(unsigned seed) : chance_(seed) {}

    void some(int steps) {
        for (int step = 0; step < steps; ++step)
            one();
    }
private:
    Size below(Size most) {
        return std::uniform_int_distribution<Size>(0, most - 1)(chance_);
    }
    std::string name() {
        return std::format("n{}", below(12));
    }
    Ref<Directory> directory() {
        Ref<Directory> at(&volume().root());
        for (Size depth = below(3); depth; --depth)
            if (Node* const next = at->find(name()); next && next->kind == kind::directory)
                at = Ref(static_cast<Directory*>(next));
        return at;
    }
    void write(File& file) {
        Bytes bytes(below(4) ? below(3000) : below(200'000));
        for (std::byte& byte : bytes)
            byte = static_cast<std::byte>(chance_());
        const Size at = below(3) ? below(file.contents.size() + 1) : below(300'000);
        mcpplibs::mtest::expect(file.contents.write(at, bytes) == kOk);
        file.was_modified();
    }
    void one() {
        const Ref<Directory> in = directory();
        const std::string called = name();
        const Ref<Node> node(in->find(called));
        switch (below(9)) {
            case 0:
                if (!node)
                    in->add(called, made<Directory>());
                break;
            case 1:
                if (!node)
                    in->add(called, made<Link>(std::format("to/{}", below(1000))));
                break;
            case 2:
            case 3:
                if (!node) {
                    const Ref<File> file = made<File>();
                    write(*file);
                    in->add(called, file);
                    break;
                }
                [[fallthrough]];
            case 4:
            case 5:
                if (node && node->kind == kind::file)
                    write(*node.as<File>());
                break;
            case 6:
                if (node && node->kind == kind::file) {
                    File& file = *node.as<File>();
                    mcpplibs::mtest::expect(
                        file.contents.resize(below(file.contents.size() * 2 + 1)) == kOk);
                    file.was_modified();
                }
                break;
            case 7:
                // Another name for it, in place of its own or beside it.
                if (node && node->kind != kind::directory) {
                    if (below(2))
                        in->remove(called);
                    const Ref<Directory> other = directory();
                    const std::string to = name();
                    if (const Node* const there = other->find(to);
                        !there || there->kind != kind::directory)
                        other->add(to, node);
                } else if (node) {
                    node->executable = !node->executable;
                    node->was_changed();
                }
                break;
            case 8:
                if (node && (node->kind != kind::directory || node.as<Directory>()->empty()))
                    in->remove(called);
                break;
        }
    }
    std::mt19937 chance_;
};

struct Finished {
    std::size_t done;  // how much of what was done it takes
    std::string is;
};

}  // namespace

static UTest cases{
    "store", [] {
        using namespace mcpplibs::mtest;
        using Kind = Recorded::Kind;

        "what was put there is there again"_test = [] {
            Recorded medium;
            reopen(medium);
            const std::string text = "what is kept";
            expect(put("/a/b/file", text, true) == kOk);
            expect(page::put_link({"/a/link", 7}, {"b/file", 6}) == kOk);
            commit();
            const std::string before = told(volume().root());
            reopen(medium);
            expect(told(volume().root()) == before);
            expect(contents("/a/link") == text);
            // It is read when it is asked for, and not before.
            const Size reads = medium.reads;
            reopen(medium);
            expect(page::file_size({"/a/b/file", 9}) == 12);
            const Size opening = medium.reads - reads;
            expect(contents("/a/b/file") == text);
            expect(medium.reads - reads == opening + 1);
        };

        "wherever the writing is cut off, one whole moment is there"_test = [] {
            for (const unsigned seed : {1u, 2u, 3u}) {
                // A log that is begun anew often, and memory for less than there is.
                store().least_log(16 << 10);
                volume().limit(Size{2} << 20);
                Recorded medium;
                reopen(medium);
                Work work(seed);
                std::vector<Finished> finished{{0, ""}};
                for (int round = 0; round < 60; ++round) {
                    work.some(12);
                    commit();
                    finished.push_back({medium.done.size(), told(volume().root())});
                }
                const std::vector<Recorded::Done> done = std::move(medium.done);
                std::mt19937 chance(seed);
                Bytes settled;  // what outlasts, whatever happens
                std::size_t flushed = 0;
                std::size_t wrong = 0;
                for (std::size_t cut = 0; cut <= done.size(); ++cut) {
                    // What was not flushed is there, is not, or is there in part.
                    for (int sort = 0; sort < 4; ++sort) {
                        Bytes bytes = settled;
                        for (std::size_t at = flushed; at < cut; ++at) {
                            const Recorded::Done& one = done[at];
                            if (one.kind == Kind::resize) {
                                bytes.resize(one.at);
                                continue;
                            }
                            const bool is_last = at + 1 == cut;
                            if (sort == 1 || (sort == 2 && chance() % 2))
                                continue;
                            const std::size_t size = sort == 3 && is_last
                                                         ? chance() % (one.bytes.size() + 1)
                                                         : one.bytes.size();
                            std::copy_n(one.bytes.begin(), size,
                                        bytes.begin() + static_cast<std::ptrdiff_t>(one.at));
                        }
                        Recorded again(std::move(bytes));
                        store().close();
                        volume().clear();
                        const int error = store().open(again, Size{1} << 30, false);
                        std::size_t last = 0;
                        while (last + 1 < finished.size() && finished[last + 1].done <= cut)
                            ++last;
                        const std::string is =
                            error ? std::format("error {}", error) : told(volume().root());
                        if (is != finished[last].is &&
                            (last + 1 == finished.size() || is != finished[last + 1].is))
                            ++wrong;
                        if (flushed == cut)
                            break;
                    }
                    if (cut < done.size() && done[cut].kind == Kind::flush) {
                        for (; flushed < cut; ++flushed) {
                            const Recorded::Done& one = done[flushed];
                            if (one.kind == Kind::resize)
                                settled.resize(one.at);
                            else
                                std::ranges::copy(one.bytes,
                                                  settled.begin() +
                                                      static_cast<std::ptrdiff_t>(one.at));
                        }
                        ++flushed;
                    }
                }
                expect(wrong == 0) << "of" << done.size() << "cuts," << wrong << "were not whole";
            }
            store().least_log(Size{4} << 20);
            volume().limit(Size{512} << 20);
        };

        "work goes on after a cut as it would have"_test = [] {
            store().least_log(16 << 10);
            Recorded medium;
            reopen(medium);
            Work work(7);
            for (int round = 0; round < 40; ++round) {
                work.some(10);
                commit();
                const std::string before = told(volume().root());
                reopen(medium);
                expect(told(volume().root()) == before);
            }
            store().least_log(Size{4} << 20);
        };

        "it is whole however often it is cut off, whatever of the last writing is there"_test = [] {
            // Of what was not flushed each thing is there or is not, the length of the
            // medium as well.
            std::size_t wrong = 0;
            for (unsigned seed = 1; seed <= 40; ++seed) {
                store().least_log(8 << 10);
                auto medium = std::make_unique<Recorded>();
                reopen(*medium);
                Work work(seed);
                std::mt19937 chance(seed);
                for (int round = 0; round < 150; ++round) {
                    const std::string before = told(volume().root());
                    const Bytes settled = medium->now;
                    medium->done.clear();
                    if (chance() % 16 == 0) {
                        const std::string much((3 << 20) + chance() % 1000, 'm');
                        expect(put("/much", much) == kOk);
                    } else {
                        work.some(1 + static_cast<int>(chance() % 3));
                    }
                    commit();
                    const std::string after = told(volume().root());
                    const std::vector<Recorded::Done>& done = medium->done;
                    const std::size_t cut = chance() % (done.size() + 1);
                    std::size_t flushed = cut;
                    while (flushed && done[flushed - 1].kind != Kind::flush)
                        --flushed;
                    Bytes bytes = settled;
                    Size length = bytes.size();
                    for (std::size_t at = 0; at < cut; ++at) {
                        const Recorded::Done& one = done[at];
                        const bool is_there = at < flushed || chance() % 2;
                        if (one.kind == Kind::resize) {
                            bytes.resize(std::max<Size>(bytes.size(), one.at));
                            length = is_there ? one.at : length;
                        } else if (is_there) {
                            std::ranges::copy(one.bytes,
                                              bytes.begin() + static_cast<std::ptrdiff_t>(one.at));
                            length = std::max<Size>(length, one.at + one.bytes.size());
                        }
                    }
                    bytes.resize(length);
                    auto next = std::make_unique<Recorded>(std::move(bytes));
                    store().close();
                    volume().clear();
                    const int error = store().open(*next, Size{1} << 30, false);
                    const std::string is =
                        error ? std::format("error {}", error) : told(volume().root());
                    medium = std::move(next);
                    if (is != before && is != after && (round || !is.empty())) {
                        ++wrong;
                        std::println("seed {} round {}: {}", seed, round, is.substr(0, 60));
                        break;
                    }
                }
            }
            expect(wrong == 0) << wrong << "were not whole";
            store().close();
            volume().clear();
            store().least_log(Size{4} << 20);
        };

        "room that is no longer needed is used again"_test = [] {
            store().least_log(16 << 10);
            Recorded medium;
            reopen(medium);
            const std::string text(1 << 20, 'x');
            for (int round = 0; round < 100; ++round) {
                expect(put("/same", text) == kOk);
                commit();
            }
            expect(medium.now.size() < (Size{12} << 20)) << medium.now.size();
            store().least_log(Size{4} << 20);
        };

        "a medium with no more room is said to have none, and has room again"_test = [] {
            Recorded medium;
            reopen(medium);
            const std::string text(4 << 20, 'x');
            expect(put("/one", text) == kOk);
            commit();
            const std::string before = told(volume().root());
            medium.room = medium.now.size() + 4096;
            expect(put("/two", text) == kOk);
            commit(kNoSpace);
            const std::string both = told(volume().root());
            // Nothing of it was written, and nothing is lost while the page is there.
            Recorded other(medium.now);
            reopen(other);
            expect(told(volume().root()) == before);
            reopen(medium);
            medium.room = Size{1} << 30;
            expect(put("/two", text) == kOk);
            commit();
            expect(both.size() == told(volume().root()).size());
        };

        "the room of what was removed is there for the next, where there is no other"_test = [] {
            Recorded medium;
            store().close();
            volume().clear();
            expect(store().open(medium, Size{24} << 20, false) == kOk);
            const std::string text(8 << 20, 'x');
            for (int round = 0; round < 5; ++round) {
                expect(put("/one", text) == kOk);
                commit();
                // One that is still open has its room until it is closed.
                const int open = page::open_file({"/one", 4});
                expect(page::remove({"/one", 4}) == kOk);
                commit();
                expect(put("/two", text) == kOk);
                commit(kNoSpace);
                page::close_file(static_cast<unsigned>(open));
                commit();
                expect(contents("/two") == text);
                expect(page::remove({"/two", 4}) == kOk);
                commit();
            }
        };

        "a file is put in pieces, more of it than is held in memory"_test = [] {
            Recorded medium;
            reopen(medium);
            volume().limit(Size{4} << 20);
            expect(put("/file", "before") == kOk);
            commit();
            const Size taken = store().taken();
            std::string whole;
            const auto pieces = [&](unsigned file, int count) {
                for (int index = 0; index < count; ++index) {
                    const std::string piece((1 << 20) + index, static_cast<char>('a' + index));
                    expect(page::add_to_file(file, {piece.data(), piece.size()}) == kOk);
                    whole += piece;
                    commit();
                }
            };
            const unsigned file = page::new_file(false);
            pieces(file, 10);
            // Nobody finds it, and a volume that is opened again does not have it.
            expect(contents("/file") == "before");
            const std::string is = told(volume().root());
            page::close_file(file);
            commit();
            expect(told(volume().root()) == is);
            expect(store().taken() < taken + (Size{1} << 20)) << store().taken();
            // One is under way as the log is begun anew, and all of it is there in the end.
            store().least_log(256);
            whole.clear();
            const unsigned again = page::new_file(false);
            pieces(again, 10);
            Recorded cut(medium.now);
            expect(page::name_file(again, {"/file", 5}) == kOk);
            page::close_file(again);
            commit();
            expect(contents("/file") == whole);
            reopen(medium);
            expect(contents("/file") == whole);
            reopen(cut);
            expect(contents("/file") == "before");
            expect(store().taken() < taken + (Size{1} << 20)) << store().taken();
            store().least_log(Size{4} << 20);
            volume().limit(Size{512} << 20);
        };

        "a file is as long as there is room for its parts"_test = [] {
            Recorded medium;
            reopen(medium);
            volume().limit(Size{8} << 20);
            const Size before = volume().used();
            {
                const Ref<File> file = made<File>();
                expect(file->contents.resize(Contents::kLongest) == kNoSpace);
                expect(file->contents.resize(Contents::kLongest + 1) == kNoSpace);
                expect(file->contents.size() == 0);
                expect(file->contents.resize(Size{1} << 32) == kOk);
                const std::byte one{1};
                expect(file->contents.write(Size{1} << 32, {&one, 1}) == kOk);
                std::byte back{};
                expect(file->contents.read(Size{1} << 32, {&back, 1}) == kOk);
                expect(back == one);
            }
            commit();  // which held the file until now
            expect(volume().used() == before);
            volume().limit(Size{512} << 20);
        };

        "the page renames and removes names, and puts nothing over a directory"_test = [] {
            Recorded medium;
            reopen(medium);
            expect(put("/a/file", "one") == kOk);
            expect(page::put_link({"/a/link", 7}, {"file", 4}) == kOk);
            expect(put("/a", "two") == kIsDirectory);
            expect(page::put_link({"/a", 2}, {"file", 4}) == kIsDirectory);
            expect(page::rename({"/a/file", 7}, {"/a/file", 7}) == kOk);
            expect(page::file_size({"/a/link", 7}) == 3);
            expect(page::rename({"/a/file", 7}, {"/a", 2}) == kIsDirectory);
            expect(page::rename({"/a/link", 7}, {"/a/other", 8}) == kOk);
            expect(page::file_size({"/a/other", 8}) == 3);
            expect(page::remove({"/a/other", 8}) == kOk);
            expect(page::file_size({"/a/file", 7}) == 3);
        };

        "what is no volume is not taken for one, and is left as it is"_test = [] {
            Recorded other(Bytes(20'000, std::byte{7}));
            reopen(other, kInvalid);
            expect(other.done.empty());
            store().close();
            volume().clear();
        };
    }};
