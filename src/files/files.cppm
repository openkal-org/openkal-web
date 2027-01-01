// The files as a program has them: open files, directories with the rights they were given, and the
// operations of openkal.fs and openkal.map.
export module openkal.web:files;
import std;
import :object;
import :process;
import :stream;
import :types;
import :volume;

export namespace okweb {

class OpenFile final : public Stream {
public:
    OpenFile(Ref<File> file, Size flags) : file_(std::move(file)), flags_(flags) {}
    ~OpenFile() override;
    OpenFile* open_file() override {
        return this;
    }

    Word read(Guard& guard, Size to, Size size, Size until) override;
    Word write(Guard& guard, Size from, Size size, Size until) override;

    Word read_at(Guard& guard, Size to, Size size, Size offset);
    Word write_at(Guard& guard, Size from, Size size, Size offset);
    int flush(Guard& guard) override;
    // Bytes of this module, where a write of the program would put them.
    int append(std::string_view bytes);
    int seek(Word offset, int whence, Size& position);
    int truncate(Size size);
    int lock(Guard& guard, Size start, Size size, Size mode);
    int unlock(Size start, Size size);

    File& file() const {
        return *file_;
    }
    bool reads() const {
        return flags_ & open::read;
    }
    bool writes() const {
        return flags_ & open::write;
    }
private:
    Word write_where(Guard& guard, Size from, Size size, auto&& place, auto&& done);
    void free_range(Size begin, Size end);
    Ref<File> file_;
    Size flags_;
    Size position_ = 0;
};

// What was reached beneath a directory, written to a file of whoever asked for it.
class Record final : public Object {
public:
    explicit Record(Ref<OpenFile> file) : file_(std::move(file)) {}
    ~Record() override {
        write_out();
    }
    void add(char kind, std::string_view name);
    void write_out();
private:
    Ref<OpenFile> file_;
    std::set<std::string, std::less<>> seen_;
    std::string batch_;
};

// The last entry of a record, of each program that held a handle on it and ended by itself.
class RecordEnd final : public Ending {
public:
    explicit RecordEnd(Ref<OpenFile> file) : file_(std::move(file)) {}
    void program_ended() override;
private:
    Ref<OpenFile> file_;
};

class OpenDirectory final : public Object {
public:
    struct Recorded {
        Ref<Record> record;
        std::string prefix;  // this directory, from the one the record is of
    };

    explicit OpenDirectory(Ref<Directory> of) : directory_(std::move(of)) {}

    Directory& directory() const {
        return *directory_;
    }
    Size rights() const {
        return rights_;
    }
    bool read_only() const {
        return rights_ & rights::read_only;
    }
    // What a name beneath this refers to.
    Volume::Found find(std::string_view name, bool follow, const Covers* covers) const;
    // The same directory, or one beneath it, with the rights of this and those that are added.
    Ref<OpenDirectory> beneath(Ref<Directory> directory, std::string_view name, Size rights) const;
    Ref<OpenDirectory> with(Size more, Ref<Record> record) const;
    void record(char kind, std::string_view name) const;
    // Another handle on it, for a program that is given it.
    Ref<OpenDirectory> copy() const {
        return beneath(directory_, ".", rights_);
    }

    // Listings that were begun and not read to their end: the last name each gave.
    std::map<Size, std::optional<std::string>> listings;
    Size next_listing = 1;
private:
    Ref<Directory> directory_;
    Size rights_ = 0;
    std::vector<Recorded> records_;
};

namespace files {

struct Name {
    Word directory;
    Word address;
    Word length;
};

// What a name refers to, for an operation that is not one on files.
Volume::Found find(Guard& guard, Name name);
// The same for one that is to be made or changed, or of which a link at its end is meant itself.
Volume::Found find_for(Guard& guard, Name name, bool follow, bool writes);

Word preopen_count(Guard& guard);
int preopen(Guard& guard, Word index, Word out, Word name, Word room, Word length);
Word properties(Guard& guard, Word directory);
int open_directory(Guard& guard, Name name, Word out);
int open(Guard& guard, Name name, Size flags, Word out);
int flush_directory(Guard& guard, Word directory);
int seek(Guard& guard, Word file, Word offset, int whence, Word result);
int truncate(Guard& guard, Word file, Size size);
Word read_at(Guard& guard, Word file, Word to, Word size, Size offset);
Word write_at(Guard& guard, Word file, Word from, Word size, Size offset);
int info(Guard& guard, Name name, Size flags, std::uint32_t wanted, Word out);
int file_info(Guard& guard, Word file, std::uint32_t wanted, Word out);
int set_modified(Guard& guard, Word file, Size when);
int set_modified_at(Guard& guard, Name name, Size when);
int set_executable_at(Guard& guard, Name name, bool executable);
int set_writable_at(Guard& guard, Name name, bool writable);
int make_directory(Guard& guard, Name name);
int remove(Guard& guard, Name name);
int rename(Guard& guard, Name from, Name to, Size flags);
int link(Guard& guard, Name name, Word target, Word target_length, Size flags);
Word read_link(Guard& guard, Name name, Word out, Word room);
int hard_link(Guard& guard, Name from, Name to);
Word resolved_name(Guard& guard, Name name, Word out, Word room);
int lock(Guard& guard, Word file, Size start, Size size, Size mode);
int unlock(Guard& guard, Word file, Size start, Size size);
int capacity(Guard& guard, Word directory, Word total, Word available);
int list_begin(Guard& guard, Word directory, Word iterator);
int list_next(Guard& guard, Word directory, Word iterator, Word name, Word room, Word length,
              Word kind);
int list_next_info(Guard& guard, Word directory, Word iterator, Word name, Word room, Word length,
                   std::uint32_t wanted, Word info);
int attenuate(Guard& guard, Word directory, Word rights, Word out);

int map(Guard& guard, Word file, Size offset, Size length, Size how, Word out);
// The regions of a program in a copy of its memory; not where one is written together with others.
int copy_regions(const Process& from, Process& to);
int map_sync(Guard& guard, Word region, Size length);
void map_release(Guard& guard, Word region, Size length);

}  // namespace files

}  // namespace okweb
