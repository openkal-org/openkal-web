module openkal.web;
import std;
import :files;
import :guest;
import :host;
import :memory;
import :object;
import :process;
import :store;
import :stream;
import :types;
import :volume;

namespace okweb {

// --- an open file --------------------------------------------------------------------------------

OpenFile::~OpenFile() {
    free_range(0, kForever);
    file_->unlocked.wake_all();
}

namespace {

// What is moved without letting the lock go in between.
constexpr Size kPiece = Size{1} << 20;

// The parts of a file that are to be read or written in one piece are in memory, and there is room
// for more. Where they are is asked again after each wait; that ends where memory is too short.
int prepare(Guard& guard, File& file, auto&& place, Size size, bool writes) {
    constexpr int kTries = 4;
    for (int tried = 0; tried < kTries; ++tried) {
        bool waited = false;
        if (writes)
            if (const int error = store().make_room(guard, size, waited))
                return error;
        if (const int error = store().fetch(guard, file, place(), size, writes, waited))
            return error;
        if (!waited)
            break;
    }
    return kOk;
}

}  // namespace

Word OpenFile::read_at(Guard& guard, Size to, Size size, Size offset) {
    if (!reads())
        return -kPermission;
    Contents& contents = file_->contents;
    Size done = 0;
    while (done < size) {
        const Size at = offset + done;
        int error =
            prepare(guard, *file_, [at] { return at; }, std::min(size - done, kPiece), false);
        if (!error && at >= contents.size())
            break;
        const Size now =
            std::min({size - done, kPiece, contents.size() - std::min(at, contents.size())});
        if (!error)
            error = contents.give(at, now, to + done);
        if (error && !done)
            return -error;
        if (error)
            break;
        done += now;
    }
    return static_cast<Word>(done);
}

Word OpenFile::write_where(Guard& guard, Size from, Size size, auto&& place, auto&& after) {
    if (!writes())
        return -kPermission;
    Size done = 0;
    while (done < size) {
        const Size now = std::min(size - done, kPiece);
        int error = prepare(guard, *file_, place, now, true);
        const Size at = place();
        if (!error)
            error = file_->contents.take(at, now, from + done);
        if (error && !done)
            return -error;
        if (error)
            break;
        done += now;
        after(at + now);
    }
    if (done)
        file_->was_modified();
    return static_cast<Word>(done);
}

Word OpenFile::write_at(Guard& guard, Size from, Size size, Size offset) {
    return write_where(guard, from, size, [&] { return offset; }, [&](Size end) { offset = end; });
}

Word OpenFile::read(Guard& guard, Size to, Size size, Size) {
    // Where it reads is known once the bytes are there: another task may have read on meanwhile.
    if (reads())
        if (const int error =
                prepare(guard, *file_, [this] { return position_; }, std::min(size, kPiece), false))
            return -error;
    const Size from = position_;
    const Word moved = read_at(guard, to, size, from);
    if (moved > 0)
        position_ = from + as_size(moved);
    return moved;
}

Word OpenFile::write(Guard& guard, Size from, Size size, Size) {
    return write_where(
        guard, from, size,
        [this] { return flags_ & open::append ? file_->contents.size() : position_; },
        [this](Size end) { position_ = end; });
}

int OpenFile::flush(Guard& guard) {
    return store().settle(guard);
}

int OpenFile::append(std::string_view bytes) {
    if (flags_ & open::append)
        position_ = file_->contents.size();
    const int error = file_->contents.write(position_, std::as_bytes(std::span(bytes)));
    if (error)
        return error;
    position_ += bytes.size();
    file_->was_modified();
    return kOk;
}

int OpenFile::seek(Word offset, int whence, Size& position) {
    Size from = 0;
    if (whence == 1)
        from = position_;
    else if (whence == 2)
        from = file_->contents.size();
    else if (whence != 0)
        return kInvalid;
    const Size to = from + as_size(offset);
    if (static_cast<Word>(to) < 0)
        return kInvalid;
    position_ = position = to;
    return kOk;
}

int OpenFile::truncate(Size size) {
    if (!writes())
        return kPermission;
    // A file is not shortened beneath a shared region of it.
    if (size < file_->contents.size() && !file_->shared.empty())
        return kPermission;
    if (const int error = file_->contents.resize(size))
        return error;
    file_->was_modified();
    return kOk;
}

void OpenFile::free_range(Size begin, Size end) {
    std::vector<File::Locked> left;
    std::vector<File::Locked>& locks = file_->locks;
    std::erase_if(locks, [&](const File::Locked& held) {
        if (held.holder != this || held.end <= begin || held.begin >= end)
            return false;
        if (held.begin < begin)
            left.push_back({this, held.begin, begin, held.exclusive});
        if (held.end > end)
            left.push_back({this, end, held.end, held.exclusive});
        return true;
    });
    locks.append_range(left);
}

int OpenFile::lock(Guard& guard, Size start, Size size, Size mode) {
    const Size sort = mode & (lock::shared | lock::exclusive);
    if (mode & ~(lock::shared | lock::exclusive | lock::wait | lock::ask))
        return kInvalid;
    if (sort != lock::shared && sort != lock::exclusive)
        return kInvalid;
    if ((mode & lock::ask) && (mode & lock::wait))
        return kInvalid;
    const Size end = size ? start + size : kForever;
    if (end < start)
        return kInvalid;
    const bool exclusive = sort == lock::exclusive;
    const Ref<File> file = file_;
    const auto in_the_way = [&](const File::Locked& held) {
        return held.holder != this && held.begin < end && held.end > start &&
               (exclusive || held.exclusive);
    };
    while (std::ranges::any_of(file->locks, in_the_way)) {
        if (!(mode & lock::wait))
            return kAgain;
        if (file->unlocked.wait(guard, kForever) != Waited::woken)
            return kAgain;
    }
    if (mode & lock::ask)
        return kOk;
    free_range(start, end);
    file->locks.push_back({this, start, end, exclusive});
    // A lock that takes the place of a stronger one may be what somebody waits for.
    file->unlocked.wake_all();
    return kOk;
}

int OpenFile::unlock(Size start, Size size) {
    const Size end = size ? start + size : kForever;
    if (end < start)
        return kInvalid;
    free_range(start, end);
    file_->unlocked.wake_all();
    return kOk;
}

// --- a record ------------------------------------------------------------------------------------

void Record::add(char kind, std::string_view name) {
    std::string entry(1, kind);
    entry += name;
    entry += '\0';
    if (!seen_.insert(entry).second)
        return;
    batch_ += entry;
    constexpr std::size_t kBatch = 16384;
    if (batch_.size() >= kBatch)
        write_out();
}

void Record::write_out() {
    if (!batch_.empty())
        file_->append(batch_);
    batch_.clear();
}

void RecordEnd::program_ended() {
    file_->append(std::string_view("e\0", 2));
}

// --- an open directory ---------------------------------------------------------------------------

namespace {

std::string joined(std::string_view prefix, std::string_view name) {
    std::string whole(prefix);
    for (const auto part : std::views::split(name, '/')) {
        const std::string_view component(part);
        if (component.empty() || component == ".")
            continue;
        if (!whole.empty())
            whole += '/';
        whole += component;
    }
    return whole;
}

}  // namespace

Volume::Found OpenDirectory::find(std::string_view name, bool follow, const Covers* covers) const {
    return volume().find(*directory_, name,
                         {.follow_last = follow,
                          .no_links = (rights_ & rights::no_resolve) != 0,
                          .covers = covers});
}

Ref<OpenDirectory> OpenDirectory::beneath(Ref<Directory> directory, std::string_view name,
                                          Size rights) const {
    Ref<OpenDirectory> opened = made<OpenDirectory>(std::move(directory));
    opened->rights_ = rights;
    for (const Recorded& recorded : records_)
        opened->records_.push_back({recorded.record, joined(recorded.prefix, name)});
    return opened;
}

Ref<OpenDirectory> OpenDirectory::with(Size more, Ref<Record> record) const {
    Ref<OpenDirectory> derived = beneath(directory_, ".", rights_);
    derived->rights_ |= more & ~rights::recorded;
    if (record)
        derived->records_.push_back({std::move(record), {}});
    return derived;
}

void OpenDirectory::record(char kind, std::string_view name) const {
    for (const Recorded& recorded : records_) {
        const std::string whole = joined(recorded.prefix, name);
        recorded.record->add(kind, whole.empty() ? "." : whole);
    }
}

// --- the operations ------------------------------------------------------------------------------

namespace files {

namespace {

// A directory of the program and a name beneath it, as an operation is given them.
struct Named {
    int error = kInvalid;
    const OpenDirectory* directory = nullptr;
    std::string name;
    const Process* process = nullptr;

    // What the name refers to, and with which rights. Where a program was given several
    // directories, one of them may lie in another: what is in it has its rights, however it is
    // reached. A program that is held to what it was given is led out of that by no link.
    Volume::Found find(bool follow = true, bool writes = false) const {
        Volume::Found found = directory->find(name, follow, &process->covers);
        found.rights = directory->rights();
        if (!found.error && (process->confined() || !process->covers.empty())) {
            const Directory& place = found.node && found.name.empty()
                                         ? static_cast<const Directory&>(*found.node)
                                         : *found.directory;
            const Directory* const there = given_above(place);
            const Directory* const here = given_above(directory->directory());
            if (!there && process->confined())
                found.error = kPermission;
            else if (there && there != here)
                found.rights = rights_of(there) | (directory->rights() & ~rights_of(here));
        }
        if (!found.error && writes && (found.rights & rights::read_only))
            found.error = kPermission;
        return found;
    }
private:
    // The directory the program was given that a place lies in: the nearest one above it.
    const Directory* given_above(const Directory& place) const {
        for (const Directory* at = &place; at; at = at->parent)
            for (const Process::Preopen& preopen : process->preopens)
                if (&static_cast<const OpenDirectory&>(*preopen.directory).directory() == at)
                    return at;
        return nullptr;
    }
    Size rights_of(const Directory* given) const {
        Size all = 0;
        for (const Process::Preopen& preopen : process->preopens) {
            const auto& directory = static_cast<const OpenDirectory&>(*preopen.directory);
            if (&directory.directory() == given)
                all |= directory.rights();
        }
        return all;
    }
};

Named named(Guard& guard, Name given) {
    Named found;
    found.process = &guard.process();
    found.directory =
        guard.process().handles.find<OpenDirectory>(Handle::directory, given.directory);
    if (!found.directory)
        return found;
    std::optional<std::string> name = guest::text(given.address, given.length, Volume::kNameLimit);
    if (!name || name->empty())
        return found;
    found.name = std::move(*name);
    found.error = kOk;
    return found;
}

OpenFile* file_of(Guard& guard, Word file) {
    // What came beside the bytes of a stream is a file by its kind, whatever it is.
    Stream* const stream = guard.process().handles.find<Stream>(Handle::file, file);
    return stream ? stream->open_file() : nullptr;
}

// Where each field ends, for a caller whose structure ends before it.
namespace ends {
constexpr std::size_t size = 16;
constexpr std::size_t modified = 24;
constexpr std::size_t identity = 40;
constexpr std::size_t writable = 48;
constexpr std::size_t executable = 52;
constexpr std::size_t changed = 64;
}  // namespace ends

int fill(const Node* node, std::uint32_t wanted, Word out) {
    std::uint32_t room = 0;
    constexpr std::uint32_t kLeast = 2 * sizeof(std::uint32_t);
    if (!out || !host::read(&room, as_size(out), sizeof room) || room < kLeast)
        return kInvalid;
    NodeInfo told{};
    told.self_size = room;
    told.present = info::kind;
    told.kind = node ? node->kind : kind::absent;
    const auto tell = [&](std::uint32_t field, std::size_t end) {
        if ((wanted & field) && end <= room)
            told.present |= field;
        return (told.present & field) != 0;
    };
    if (node) {
        if (node->kind == kind::file && tell(info::size, ends::size))
            told.size = static_cast<const File*>(node)->contents.size();
        if (node->kind == kind::link && tell(info::size, ends::size))
            told.size = static_cast<const Link*>(node)->target.size();
        if (tell(info::modified, ends::modified))
            told.modified = node->modified;
        if (tell(info::identity, ends::identity)) {
            told.identity[0] = node->identity;
            told.identity[1] = 1;
        }
        if (tell(info::writable, ends::writable))
            told.writable = node->writable;
        if (node->kind == kind::file && tell(info::executable, ends::executable))
            told.executable = node->executable;
        if (tell(info::changed, ends::changed))
            told.changed = node->changed;
    }
    const Size size = std::min<Size>(room, sizeof told);
    return host::write(as_size(out), &told, size) ? kOk : kInvalid;
}

int removable(const Node& node) {
    if (node.kind != kind::directory)
        return kOk;
    return static_cast<const Directory&>(node).empty() ? kOk : kNotEmpty;
}

}  // namespace

Word preopen_count(Guard& guard) {
    return static_cast<Word>(guard.process().preopens.size());
}

int preopen(Guard& guard, Word index, Word out, Word name, Word room, Word length) {
    std::vector<Process::Preopen>& preopens = guard.process().preopens;
    if (as_size(index) >= preopens.size())
        return kInvalid;
    Process::Preopen& preopen = preopens[static_cast<std::size_t>(index)];
    Handles& handles = guard.process().handles;
    // A program that released it and asks again is given it again.
    if (!handles.find(Handle::directory, preopen.handle)) {
        preopen.handle = handles.add(Handle::directory, preopen.directory);
    }
    if (guest::copy(preopen.name, name, room) < 0)
        return kInvalid;
    if (length && !guest::give(length, Size{preopen.name.size()}))
        return kInvalid;
    return guest::give(out, preopen.handle) ? kOk : kInvalid;
}

Word properties(Guard& guard, Word directory) {
    const auto* const opened =
        guard.process().handles.find<OpenDirectory>(Handle::directory, directory);
    if (!opened)
        return 0;
    Size all = traits::properties;
    if (opened->rights() & rights::read_only)
        all |= traits::read_only;
    if (opened->rights() & rights::unchanging)
        all |= traits::unchanging;
    if (opened->rights() & rights::no_resolve)
        all |= traits::no_resolve;
    return static_cast<Word>(all);
}

int open_directory(Guard& guard, Name given, Word out) {
    const Named base = named(guard, given);
    if (base.error)
        return base.error;
    const Volume::Found found = base.find();
    if (found.error)
        return found.error;
    if (!found.node) {
        base.directory->record('a', base.name);
        return kNotFound;
    }
    if (found.node->kind != kind::directory)
        return found.node->kind == kind::link ? kPermission : kNotDirectory;
    base.directory->record('s', base.name);
    const Word handle =
        guard.process().handles.add(Handle::directory,
                                    base.directory->beneath(found.node.as<Directory>(), base.name,
                                                            found.rights));
    return guest::give(out, handle) ? kOk : kInvalid;
}

int open(Guard& guard, Name given, Size flags, Word out) {
    if (flags & ~open::all)
        return kInvalid;
    if (!(flags & (open::read | open::write)))
        return kInvalid;
    if ((flags & (open::create | open::truncate | open::append)) && !(flags & open::write))
        return kInvalid;
    if ((flags & open::exclusive) && !(flags & open::create))
        return kInvalid;
    Handles& handles = guard.process().handles;
    if (flags & open::anonymous) {
        if (given.length)
            return kInvalid;
        const Word handle = handles.add(Handle::file, made<OpenFile>(made<File>(), flags));
        return guest::give(out, handle) ? kOk : kInvalid;
    }
    const Named base = named(guard, given);
    if (base.error)
        return base.error;
    // A name that is to be made by this opening is one nothing has, a link neither.
    const bool alone = (flags & open::exclusive) != 0;
    const Volume::Found found = base.find(!alone, (flags & open::write) != 0);
    if (found.error)
        return found.error;
    Ref<Node> node = found.node;
    if (node) {
        if (alone)
            return kExists;
        if (node->kind == kind::directory)
            return kIsDirectory;
        if (node->kind != kind::file)
            return kPermission;
        if ((flags & open::write) && !node->writable)
            return kPermission;
    } else {
        if (!(flags & open::create)) {
            base.directory->record('a', base.name);
            return kNotFound;
        }
        node = made<File>();
        found.directory->add(found.name, node);
    }
    const Ref<File> file = node.as<File>();
    if (flags & open::truncate) {
        if (file->contents.size() && !file->shared.empty())
            return kPermission;
        if (file->contents.size())
            file->was_modified();
        file->contents.resize(0);
    }
    if (flags & open::read)
        base.directory->record('r', base.name);
    if (flags & open::write)
        base.directory->record('w', base.name);
    const Word handle = handles.add(Handle::file, made<OpenFile>(file, flags));
    return guest::give(out, handle) ? kOk : kInvalid;
}

Volume::Found find_for(Guard& guard, Name given, bool follow, bool writes) {
    const Named base = named(guard, given);
    if (base.error)
        return {.error = base.error};
    return base.find(follow, writes);
}

Volume::Found find(Guard& guard, Name given) {
    const Named base = named(guard, given);
    if (base.error)
        return {.error = base.error};
    Volume::Found found = base.find();
    if (!found.error)
        base.directory->record(found.node ? 'r' : 'a', base.name);
    return found;
}

int flush_directory(Guard& guard, Word directory) {
    if (!guard.process().handles.find(Handle::directory, directory))
        return kInvalid;
    return store().settle(guard);
}

int seek(Guard& guard, Word file, Word offset, int whence, Word result) {
    OpenFile* const opened = file_of(guard, file);
    if (!opened)
        return kInvalid;
    Size position = 0;
    if (const int error = opened->seek(offset, whence, position))
        return error;
    return !result || guest::give(result, position) ? kOk : kInvalid;
}

int truncate(Guard& guard, Word file, Size size) {
    OpenFile* const opened = file_of(guard, file);
    return opened ? opened->truncate(size) : kInvalid;
}

Word read_at(Guard& guard, Word file, Word to, Word size, Size offset) {
    const Ref<OpenFile> opened(file_of(guard, file));
    return opened ? opened->read_at(guard, as_size(to), as_size(size), offset) : -kInvalid;
}

Word write_at(Guard& guard, Word file, Word from, Word size, Size offset) {
    const Ref<OpenFile> opened(file_of(guard, file));
    return opened ? opened->write_at(guard, as_size(from), as_size(size), offset) : -kInvalid;
}

int info(Guard& guard, Name given, Size flags, std::uint32_t wanted, Word out) {
    if (flags & ~kNoResolve)
        return kInvalid;
    const Named base = named(guard, given);
    if (base.error)
        return base.error;
    const Volume::Found found = base.find(!(flags & kNoResolve));
    // What leads to nothing has been answered: it is absent.
    if (found.error && found.error != kNotFound && found.error != kNotDirectory)
        return found.error;
    const Node* const node = found.error ? nullptr : found.node.get();
    base.directory->record(node ? 's' : 'a', base.name);
    return fill(node, wanted, out);
}

int file_info(Guard& guard, Word file, std::uint32_t wanted, Word out) {
    OpenFile* const opened = file_of(guard, file);
    return opened ? fill(&opened->file(), wanted, out) : kInvalid;
}

int set_modified(Guard& guard, Word file, Size when) {
    OpenFile* const opened = file_of(guard, file);
    if (!opened)
        return kInvalid;
    if (!opened->writes())
        return kPermission;
    opened->file().modified = when;
    opened->file().was_changed();
    return kOk;
}

namespace {

// The node a name finally refers to, for an operation that changes what is recorded of it.
struct Marked {
    int error = kOk;
    Ref<Node> node;
};

Marked marked(Guard& guard, Name given) {
    const Named base = named(guard, given);
    if (base.error)
        return {base.error, {}};
    const Volume::Found found = base.find(true, true);
    if (found.error)
        return {found.error, {}};
    if (!found.node)
        return {kNotFound, {}};
    if (found.node->kind == kind::link)
        return {kPermission, {}};
    base.directory->record('w', base.name);
    return {kOk, found.node};
}

}  // namespace

int set_modified_at(Guard& guard, Name given, Size when) {
    const Marked found = marked(guard, given);
    if (found.error)
        return found.error;
    found.node->modified = when;
    found.node->was_changed();
    return kOk;
}

int set_executable_at(Guard& guard, Name given, bool executable) {
    const Marked found = marked(guard, given);
    if (found.error)
        return found.error;
    if (found.node->kind == kind::directory)
        return kIsDirectory;
    found.node->executable = executable;
    found.node->was_changed();
    return kOk;
}

int set_writable_at(Guard& guard, Name given, bool writable) {
    const Marked found = marked(guard, given);
    if (found.error)
        return found.error;
    found.node->writable = writable;
    found.node->was_changed();
    return kOk;
}

int make_directory(Guard& guard, Name given) {
    const Named base = named(guard, given);
    if (base.error)
        return base.error;
    const Volume::Found found = base.find(false, true);
    if (found.error)
        return found.error;
    if (found.node)
        return kExists;
    found.directory->add(found.name, made<Directory>());
    base.directory->record('w', base.name);
    return kOk;
}

int remove(Guard& guard, Name given) {
    const Named base = named(guard, given);
    if (base.error)
        return base.error;
    const Volume::Found found = base.find(false, true);
    if (found.error)
        return found.error;
    if (!found.node)
        return kNotFound;
    if (found.name.empty())
        return kInvalid;
    if (const int error = removable(*found.node))
        return error;
    found.directory->remove(found.name);
    found.node->was_changed();
    base.directory->record('w', base.name);
    return kOk;
}

int rename(Guard& guard, Name given_from, Name given_to, Size flags) {
    if (flags & ~(rename::no_replace | rename::keep_access))
        return kInvalid;
    if (flags == (rename::no_replace | rename::keep_access))
        return kInvalid;
    const Named source = named(guard, given_from);
    if (source.error)
        return source.error;
    const Named target = named(guard, given_to);
    if (target.error)
        return target.error;
    const Volume::Found from = source.find(false, true);
    if (from.error)
        return from.error;
    if (!from.node)
        return kNotFound;
    const Volume::Found to = target.find(false, true);
    if (to.error)
        return to.error;
    if (from.name.empty() || to.name.empty())
        return kInvalid;
    const bool moves_directory = from.node->kind == kind::directory;
    if (moves_directory)
        for (const Directory* at = to.directory.get(); at; at = at->parent)
            if (at == from.node.get())
                return kInvalid;
    if (to.node) {
        if (flags & rename::no_replace)
            return kExists;
        if (to.node == from.node)
            return kOk;
        const bool replaces_directory = to.node->kind == kind::directory;
        if (moves_directory && !replaces_directory)
            return kNotDirectory;
        if (!moves_directory && replaces_directory)
            return kIsDirectory;
        if (const int error = removable(*to.node))
            return error;
        if ((flags & rename::keep_access) && to.node->kind == kind::file &&
            from.node->kind == kind::file) {
            from.node->writable = to.node->writable;
            from.node->executable = to.node->executable;
        }
        to.directory->remove(to.name);
        to.node->was_changed();
    }
    const Ref<Node> node = from.directory->remove(from.name);
    to.directory->add(to.name, node);
    node->was_changed();
    source.directory->record('w', source.name);
    target.directory->record('w', target.name);
    return kOk;
}

int link(Guard& guard, Name given, Word target, Word target_length, Size flags) {
    constexpr Size kDirectory = 1;
    if (flags & ~kDirectory)
        return kInvalid;
    const Named base = named(guard, given);
    if (base.error)
        return base.error;
    std::optional<std::string> to = guest::text(target, target_length, Volume::kNameLimit);
    if (!to || to->empty())
        return kInvalid;
    const Volume::Found found = base.find(false, true);
    if (found.error)
        return found.error;
    if (found.node)
        return kExists;
    found.directory->add(found.name, made<Link>(std::move(*to)));
    base.directory->record('w', base.name);
    return kOk;
}

Word read_link(Guard& guard, Name given, Word out, Word room) {
    const Named base = named(guard, given);
    if (base.error)
        return -base.error;
    const Volume::Found found = base.find(false);
    if (found.error)
        return -found.error;
    base.directory->record(found.node ? 's' : 'a', base.name);
    if (!found.node)
        return -kNotFound;
    if (found.node->kind != kind::link)
        return -kInvalid;
    return guest::copy(found.node.as<Link>()->target, out, room);
}

int hard_link(Guard& guard, Name given_from, Name given_to) {
    const Named source = named(guard, given_from);
    if (source.error)
        return source.error;
    const Named target = named(guard, given_to);
    if (target.error)
        return target.error;
    // A second name elsewhere would let a file be written that is not to be.
    const Volume::Found from = source.find(false, true);
    if (from.error)
        return from.error;
    if (!from.node)
        return kNotFound;
    if (from.node->kind == kind::directory)
        return kIsDirectory;
    const Volume::Found to = target.find(false, true);
    if (to.error)
        return to.error;
    if (to.node)
        return kExists;
    to.directory->add(to.name, from.node);
    from.node->was_changed();
    source.directory->record('s', source.name);
    target.directory->record('w', target.name);
    return kOk;
}

Word resolved_name(Guard& guard, Name given, Word out, Word room) {
    const Named base = named(guard, given);
    if (base.error)
        return -base.error;
    const Volume::Found found = base.find();
    if (found.error)
        return -found.error;
    base.directory->record(found.node ? 's' : 'a', base.name);
    // A directory that was removed is still there for who has it, and has no name.
    if (!found.node || !found.directory->names)
        return -kNotFound;
    std::string path = volume().path(*found.directory);
    if (!found.name.empty())
        path += (path == "/" ? "" : "/") + found.name;
    return guest::copy(path, out, room);
}

int lock(Guard& guard, Word file, Size start, Size size, Size mode) {
    // Held while it waits: another task may release the handle meanwhile.
    const Ref<OpenFile> opened(file_of(guard, file));
    return opened ? opened->lock(guard, start, size, mode) : kInvalid;
}

int unlock(Guard& guard, Word file, Size start, Size size) {
    OpenFile* const opened = file_of(guard, file);
    return opened ? opened->unlock(start, size) : kInvalid;
}

int capacity(Guard& guard, Word directory, Word total, Word available) {
    if (!guard.process().handles.find(Handle::directory, directory))
        return kInvalid;
    const bool is_kept = store().is_there();
    const Size all = is_kept ? store().most() : volume().limit();
    const Size used = is_kept ? store().taken() : volume().used();
    if (total && !guest::give(total, all))
        return kInvalid;
    if (available && !guest::give(available, all - std::min(used, all)))
        return kInvalid;
    return kOk;
}

int list_begin(Guard& guard, Word directory, Word iterator) {
    auto* const opened = guard.process().handles.find<OpenDirectory>(Handle::directory, directory);
    if (!opened)
        return kInvalid;
    const Size listing = opened->next_listing++;
    opened->listings.emplace(listing, std::nullopt);
    opened->record('l', ".");
    return guest::give(iterator, listing) ? kOk : kInvalid;
}

namespace {

// The entry that is next, or null at the end, where the iterator is made zero and the name empty.
struct Entry {
    int error = kOk;
    const std::pair<const std::string, Ref<Node>>* at = nullptr;
};

Entry next_entry(Guard& guard, Word directory, Word iterator, Word name, Word room, Word length) {
    auto* const opened = guard.process().handles.find<OpenDirectory>(Handle::directory, directory);
    const std::optional<Size> listing = guest::take<Size>(iterator);
    if (!opened || !listing)
        return {kInvalid};
    const auto found = opened->listings.find(*listing);
    if (found == opened->listings.end())
        return {kInvalid};
    const auto* const entry =
        found->second ? opened->directory().after(*found->second) : opened->directory().first();
    if (!entry) {
        opened->listings.erase(found);
        return {guest::give(iterator, Size{0}) && guest::give(length, Size{0}) ? kOk : kInvalid};
    }
    if (guest::copy(entry->first, name, room) < 0)
        return {kInvalid};
    if (!guest::give(length, Size{entry->first.size()}))
        return {kInvalid};
    found->second = entry->first;
    return {kOk, entry};
}

}  // namespace

int list_next(Guard& guard, Word directory, Word iterator, Word name, Word room, Word length,
              Word kind) {
    const Entry entry = next_entry(guard, directory, iterator, name, room, length);
    if (entry.error || !entry.at)
        return entry.error;
    return !kind || guest::give(kind, std::int32_t{entry.at->second->kind}) ? kOk : kInvalid;
}

int list_next_info(Guard& guard, Word directory, Word iterator, Word name, Word room, Word length,
                   std::uint32_t wanted, Word info) {
    const Entry entry = next_entry(guard, directory, iterator, name, room, length);
    if (entry.error || !entry.at)
        return entry.error;
    return fill(entry.at->second.get(), wanted, info);
}

int attenuate(Guard& guard, Word directory, Word rights_at, Word out) {
    Handles& handles = guard.process().handles;
    const auto* const opened = handles.find<OpenDirectory>(Handle::directory, directory);
    if (!opened)
        return kInvalid;
    DirectoryRights rights{};
    constexpr Size kWithoutRecord = 16;
    std::uint32_t size = 0;
    if (!rights_at || !host::read(&size, as_size(rights_at), sizeof size))
        return kInvalid;
    if (size < kWithoutRecord)
        return kInvalid;
    if (!host::read(&rights, as_size(rights_at), std::min<Size>(size, sizeof rights)))
        return kInvalid;
    if (rights.flags &
        ~(rights::read_only | rights::unchanging | rights::recorded | rights::no_resolve))
        return kInvalid;
    Ref<Record> record;
    if (rights.flags & rights::recorded) {
        OpenFile* const file = file_of(guard, static_cast<Word>(rights.record));
        if (!file || !file->writes())
            return kInvalid;
        record = made<Record>(Ref(file));
        guard.process().endings.push_back(made<RecordEnd>(Ref(file)));
    }
    const Word handle =
        handles.add(Handle::directory, opened->with(rights.flags, std::move(record)));
    return guest::give(out, handle) ? kOk : kInvalid;
}

// --- mapped files --------------------------------------------------------------------------------

// The program's memory has no pages to share with a file, so a region is a copy of the file's
// bytes. A private one is that and nothing more. The shared regions a program has of one file are
// parts of one copy of the whole file, so that each sees at once what is written to another; the
// file has it when a region is synchronised or released. Two programs cannot have that between
// them: the second is refused as for a file that cannot be mapped, unless neither writes.
namespace {

constexpr Size kPage = 4096;

class Region final : public Object {
public:
    Region(Process& process, Ref<File> file, Size address, Size length, Size offset, Size how)
        : process_(process),
          file_(std::move(file)),
          address_(address),
          length_(length),
          offset_(offset),
          how_(how) {}

    ~Region() override {
        if (!(how_ & map::shared)) {
            memory::give_back(process_, address_, length_);
            return;
        }
        write_back();
        const auto whole =
            std::ranges::find(file_->shared, process_.number, &File::Shared::process);
        if (--whole->regions)
            return;
        memory::give_back(process_, whole->address, whole->room);
        file_->shared.erase(whole);
    }

    // What the program wrote, to the file; with a guard it may wait for room.
    int write_back(Guard* guard = nullptr) {
        if (!(how_ & map::shared) || !(how_ & map::write))
            return kOk;
        // Another worker does not have the program's memory: what was written since the region was
        // last synchronised is lost where the program is ended from outside.
        if (!running() || running()->process.get() != &process_)
            return kIo;
        for (Size done = 0; done < length_;) {
            const Size now = std::min(length_ - done, kPiece);
            const Size at = offset_ + done;
            if (guard)
                if (const int error = prepare(*guard, *file_, [at] { return at; }, now, true))
                    return error;
            if (const int error = file_->contents.take(at, now, address_ + done))
                return error;
            done += now;
        }
        file_->was_modified();
        return kOk;
    }

    Size length() const {
        return length_;
    }
    bool is_written_together() const {
        return (how_ & map::shared) && (how_ & map::write);
    }
    // The same in a copy of the program's memory.
    Ref<Object> copied(Process& to) const {
        if (how_ & map::shared) {
            const auto own = std::ranges::find(file_->shared, to.number, &File::Shared::process);
            if (own != file_->shared.end()) {
                ++own->regions;
            } else {
                File::Shared whole =
                    *std::ranges::find(file_->shared, process_.number, &File::Shared::process);
                whole.process = to.number;
                whole.regions = 1;
                file_->shared.push_back(whole);
            }
        }
        return made<Region>(to, file_, address_, length_, offset_, how_);
    }
private:
    Process& process_;
    Ref<File> file_;
    Size address_;
    Size length_;
    Size offset_;
    Size how_;
};

// Memory with a part of the file in it, and zeros up to the next page.
Size copied(Process& process, File& file, Size offset, Size length) {
    const Size room = (length + kPage - 1) / kPage * kPage;
    const Size address = memory::take(process, room, kPage, false);
    if (!address)
        return 0;
    if (!file.contents.give(offset, length, address) &&
        host::clear(address + length, room - length))
        return address;
    memory::give_back(process, address, room);
    return 0;
}

int share(Process& process, File& file, Size end, bool writes, Size& address) {
    for (File::Shared& whole : file.shared) {
        if (whole.process != process.number) {
            if (whole.written || writes)
                return kNotSupported;
            continue;
        }
        // The file is longer than it was when its bytes were copied, and the copy cannot grow.
        if (end > whole.room)
            return kNotSupported;
        whole.written |= writes;
        ++whole.regions;
        address = whole.address;
        return kOk;
    }
    const Size size = file.contents.size();
    address = copied(process, file, 0, size);
    if (!address)
        return kNoMemory;
    file.shared.push_back({process.number, address, (size + kPage - 1) / kPage * kPage, 1, writes});
    return kOk;
}

// A region by the address and the length it was given with.
std::multimap<Size, Ref<Object>>::iterator region_of(Process& process, Word region, Size length) {
    auto [at, end] = process.regions.equal_range(as_size(region));
    for (; at != end; ++at)
        if (static_cast<const Region&>(*at->second).length() == length)
            return at;
    return process.regions.end();
}

}  // namespace

int copy_regions(const Process& from, Process& to) {
    for (const auto& [address, region] : from.regions)
        if (static_cast<const Region&>(*region).is_written_together())
            return kNotSupported;
    for (const auto& [address, region] : from.regions)
        to.regions.emplace(address, static_cast<const Region&>(*region).copied(to));
    return kOk;
}

int map(Guard& guard, Word handle, Size offset, Size length, Size how, Word out) {
    if (how & ~(map::write | map::shared))
        return kInvalid;
    const Ref<OpenFile> opened(file_of(guard, handle));
    if (!opened || offset % map::alignment || !length)
        return kInvalid;
    const Ref<File> file(&opened->file());
    // What more a large one has is read as it is copied.
    constexpr Size kSome = Size{16} << 20;
    bool waited = false;
    if (const int error =
            store().fetch(guard, *file, offset, std::min(length, kSome), false, waited))
        return error;
    const Size size = file->contents.size();
    if (offset > size || length > size - offset)
        return kInvalid;
    const bool writes = (how & map::shared) && (how & map::write);
    if (!opened->reads() || (writes && !opened->writes()))
        return kPermission;
    Process& process = guard.process();
    Size address = 0;
    if (how & map::shared) {
        if (const int error = share(process, *file, offset + length, writes, address))
            return error;
        address += offset;
    } else {
        address = copied(process, *file, offset, length);
        if (!address)
            return kNoMemory;
    }
    const Ref<Region> region = made<Region>(process, file, address, length, offset, how);
    if (!guest::give(out, address))
        return kInvalid;
    process.regions.emplace(address, region);
    return kOk;
}

int map_sync(Guard& guard, Word region, Size length) {
    const auto found = region_of(guard.process(), region, length);
    if (found == guard.process().regions.end())
        return kInvalid;
    return found->second.as<Region>()->write_back(&guard);
}

void map_release(Guard& guard, Word region, Size length) {
    const auto found = region_of(guard.process(), region, length);
    if (found == guard.process().regions.end())
        return;
    // It is no region any more while its bytes go to the file.
    const Ref<Region> held = found->second.as<Region>();
    guard.process().regions.erase(found);
    held->write_back(&guard);
}

}  // namespace files

}  // namespace okweb
