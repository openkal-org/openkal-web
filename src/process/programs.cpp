module openkal.web;
import std;
import :files;
import :guest;
import :host;
import :memory;
import :object;
import :process;
import :programs;
import :stream;
import :types;
import :volume;

namespace okweb::programs {

namespace {

constexpr Size kTexts = Size{1} << 24;  // what arguments, or variables, may hold together
constexpr Size kGrants = 1024;
constexpr std::string_view kPreference = "KAL_RESOURCES";

Held* held(Guard& guard, Word process) {
    return guard.process().handles.find<Held>(Handle::process, process);
}
HeldUnit* held_unit(Guard& guard, Word unit) {
    return guard.process().handles.find<HeldUnit>(Handle::job, unit);
}

// The texts of an array of a program: an array of addresses, and one of lengths.
std::optional<std::vector<std::string>> texts(Word at, Word lengths, Word count) {
    constexpr Size kEach = 32;  // what one takes beside its letters
    std::vector<std::string> all;
    Size room = kTexts;
    for (Size index = 0; index < as_size(count); ++index) {
        const std::optional<Word> address = guest::take<Word>(at + static_cast<Word>(index * 8));
        const std::optional<Word> length =
            guest::take<Word>(lengths + static_cast<Word>(index * 8));
        if (!address || !length)
            return std::nullopt;
        if (room < kEach)
            return std::nullopt;
        std::optional<std::string> text = guest::text(*address, *length, room - kEach);
        if (!text)
            return std::nullopt;
        room -= kEach + text->size();
        all.push_back(std::move(*text));
    }
    return all;
}

// The first bytes of a file, which say what it is.
std::string beginning(File& file, std::size_t size) {
    std::string bytes(static_cast<std::size_t>(std::min<Size>(size, file.contents.size())), '\0');
    if (file.contents.read(0, std::as_writable_bytes(std::span(bytes))))
        return {};
    return bytes;
}

// A file that is started by another one: `#!', that one's name, and at most one argument for it.
struct Interpreted {
    std::string interpreter;
    std::string argument;
};
std::optional<Interpreted> interpreted(File& file) {
    constexpr std::size_t kLine = 512;
    std::string line = beginning(file, kLine);
    if (!line.starts_with("#!"))
        return std::nullopt;
    line.resize(std::min(line.find('\n'), line.size()));
    const auto trimmed = [](std::string_view text) {
        const std::size_t first = text.find_first_not_of(" \t\r");
        if (first == text.npos)
            return std::string_view{};
        return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
    };
    const std::string_view rest = trimmed(std::string_view(line).substr(2));
    const std::size_t space = rest.find_first_of(" \t");
    return Interpreted{std::string(rest.substr(0, space)),
                       space == rest.npos ? std::string{}
                                          : std::string(trimmed(rest.substr(space)))};
}

int give_streams(Guard& guard, Process& started, Word streams, Size flags) {
    std::uint64_t given[3] = {};
    if (streams && !host::read(given, as_size(streams), sizeof given))
        return kInvalid;
    const Handles& own = guard.process().handles;
    for (unsigned which = 0; which < 3; ++which) {
        Ref<Object> stream;
        if (flags & spawn::null_streams[which]) {
            if (given[which])
                return kInvalid;
            stream = made<Nothing>();
        } else {
            const Word number =
                given[which] ? static_cast<Word>(given[which]) : guard.process().streams[which];
            for (const Handle kind :
                 {Handle::stream, Handle::file, Handle::owned_stream, Handle::connection})
                if (Object* const found = own.find(kind, number))
                    stream = Ref(found);
        }
        if (!stream)
            return kInvalid;
        if ((flags & spawn::no_terminal) && static_cast<Stream&>(*stream).terminal())
            return kInvalid;
        started.streams[which] = started.handles.add(Handle::stream, stream);
    }
    return kOk;
}

// A directory given at a name beneath that of an earlier one is found there in place of what that
// one has at the name.
void cover(Process& started) {
    for (std::size_t index = 0; index < started.preopens.size(); ++index) {
        const Process::Preopen& given = started.preopens[index];
        const Process::Preopen* above = nullptr;
        const auto prefix = [](const Process::Preopen& preopen) {
            return preopen.name.ends_with('/') ? preopen.name : preopen.name + "/";
        };
        for (const Process::Preopen& earlier : started.preopens | std::views::take(index))
            if (given.name.starts_with(prefix(earlier)) && given.name != prefix(earlier) &&
                (!above || earlier.name.size() > above->name.size()))
                above = &earlier;
        if (!above)
            continue;
        Directory& from = static_cast<OpenDirectory&>(*above->directory).directory();
        const Volume::Found found =
            volume().walk(from, std::string_view(given.name).substr(prefix(*above).size()),
                          {.covers = &started.covers});
        if (found.error || !found.node || found.node->kind != kind::directory)
            continue;
        const auto* const covered = static_cast<const Directory*>(found.node.get());
        Directory& there = static_cast<OpenDirectory&>(*given.directory).directory();
        started.covers.there.insert_or_assign(covered, Ref<Object>(&there));
        started.covers.beneath.insert_or_assign(&there, covered);
    }
}

int give_directories(Guard& guard, Process& started, const Spawn& how) {
    Handles& own = guard.process().handles;
    if (!how.grants) {
        // Where it starts, and beside that what the caller itself was given.
        const auto* const work =
            own.find<OpenDirectory>(Handle::directory, static_cast<Word>(how.work));
        if (!work)
            return kInvalid;
        const std::string path = volume().path(work->directory());
        started.preopens.push_back({path, 0, work->copy()});
        const std::vector<Process::Preopen>& all = guard.process().preopens;
        for (const Process::Preopen& preopen : all | std::views::drop(1)) {
            const auto& directory = static_cast<const OpenDirectory&>(*preopen.directory);
            if (preopen.name != path)
                started.preopens.push_back({preopen.name, 0, directory.copy()});
        }
        return kOk;
    }
    if (how.grant_count > kGrants)
        return kInvalid;
    for (Size index = 0; index < how.grant_count; ++index) {
        const std::optional<Grant> grant =
            guest::take<Grant>(static_cast<Word>(how.grants + index * sizeof(Grant)));
        if (!grant)
            return kInvalid;
        const auto* const directory =
            own.find<OpenDirectory>(Handle::directory, static_cast<Word>(grant->directory));
        std::optional<std::string> name =
            guest::text(static_cast<Word>(grant->name), static_cast<Word>(grant->length),
                        Volume::kNameLimit);
        if (!directory || !name)
            return kInvalid;
        started.preopens.push_back({std::move(*name), 0, directory->copy()});
    }
    cover(started);
    return kOk;
}

// The unit it belongs to: the one that is named, a new one, or its starter's.
int give_unit(Guard& guard, Process& started, const Spawn& how, Ref<HeldUnit>& formed) {
    started.unit = guard.process().unit;
    if (!how.job)
        return how.flags & spawn::foreground ? kInvalid : kOk;
    const std::optional<Word> named = guest::take<Word>(static_cast<Word>(how.job));
    if (!named)
        return kInvalid;
    if (*named) {
        const HeldUnit* const unit = held_unit(guard, *named);
        if (!unit || !unit->controlled || (how.flags & spawn::no_terminal))
            return kInvalid;
        started.unit = unit->unit;
        return kOk;
    }
    started.unit = new_unit();
    formed = made<HeldUnit>(started.unit, true);
    return kOk;
}

int check_flags(const Spawn& how) {
    if (how.flags & ~spawn::known)
        return kInvalid;
    if (how.flags & ~spawn::answered)
        return kNotSupported;
    if (std::popcount(how.flags & (spawn::balanced | spawn::performance | spawn::economy)) > 1)
        return kInvalid;
    if ((how.flags & spawn::no_terminal) && (how.flags & spawn::foreground))
        return kInvalid;
    return kOk;
}

}  // namespace

namespace {

// Whether a file is a program of the system the page is not: an image of openkal says so in its
// first bytes (openkal SPEC 12.2).
bool is_foreign(File& file) {
    constexpr std::string_view kElf = "\x7f\x45\x4c\x46";
    constexpr std::string_view kMark("\0OPENKAL", 8);
    const std::string head = beginning(file, 16);
    return head.starts_with(kElf) && std::string_view(head).substr(8) != kMark;
}

// What the launch record of a name states (openkal-image, docs/names.md). okrun reads it where it
// is started under that name; here is no okrun, so the program is started as the record says.
struct Record {
    int error = kOk;
    std::string path;  // its own
    std::string target;
    Program program;  // what is said to it
    Ref<Directory> directory;
    bool is_image = false;
};

std::optional<Record> read_record(Directory& directory, std::string_view called) {
    constexpr Size kMost = 65536;
    constexpr std::string_view kArch = "${arch}";
    Node* const node = directory.find(std::string(called) + ".okrun");
    if (!node || node->kind != kind::file)
        return std::nullopt;
    const std::string within = volume().path(directory);
    Record record{.path = (within == "/" ? "" : within) + "/" + std::string(called) + ".okrun",
                  .directory = Ref(&directory)};
    const std::string text = beginning(static_cast<File&>(*node), kMost + 1);
    if (text.size() > kMost)
        record.error = kNotProgram;
    for (const auto part : std::views::split(text, '\n')) {
        std::string_view line(part);
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (line.empty() || line.front() == '#')
            continue;
        const std::size_t space = line.find_first_of(" \t");
        const std::string_view word = line.substr(0, space);
        const std::size_t begins = line.find_first_not_of(" \t", word.size());
        std::string value(begins == line.npos ? std::string_view{} : line.substr(begins));
        if ((word == "image" || word == "program") && record.target.empty()) {
            record.is_image = word == "image";
            if (const std::size_t at = value.find(kArch); at != value.npos)
                value.replace(at, kArch.size(), "aarch64");
            record.target = std::move(value);
        } else if (word == "arg") {
            record.program.after.push_back(std::move(value));
        } else if (const std::size_t equals = value.find('=');
                   (word == "set" || word == "prepend") && equals != value.npos && equals) {
            record.program.values.push_back(
                {value.substr(0, equals), value.substr(equals + 1), word == "prepend"});
        } else {
            // A start that would not do what the record says does not happen.
            record.error = kNotProgram;
        }
    }
    if (record.target.empty())
        record.error = kNotProgram;
    return record;
}

// The record beside a name, or beside one it leads to, a link at a time.
std::optional<Record> record_of(Volume::Found named) {
    for (int followed = 0; followed < Volume::kLinksFollowed; ++followed) {
        if (named.error || !named.node || named.name.empty())
            return std::nullopt;
        if (std::optional<Record> record = read_record(*named.directory, named.name))
            return record;
        if (named.node->kind != kind::link)
            return std::nullopt;
        named =
            volume().walk(*named.directory, named.node.as<Link>()->target, {.follow_last = false});
    }
    return std::nullopt;
}

}  // namespace

// A script is run by the program it names; what is run then is told of the script. A name with a
// record is what the record says.
Program program_at(Volume::Found found, Volume::Found named) {
    Program program;
    constexpr int kInterpreters = 4;
    bool is_interpreted = false;
    std::string sought;  // the name another file led to
    const auto refused = [&](int error) { return Program{.error = error, .path = sought}; };
    for (int depth = 0;; ++depth) {
        if (found.error)
            return refused(found.error);
        if (!found.node)
            return refused(kNotFound);
        if (found.node->kind == kind::directory)
            return refused(kIsDirectory);
        if (found.node->kind != kind::file || !found.node->executable)
            return refused(kPermission);
        program.file = found.node.as<File>();
        const std::string directory = volume().path(*found.directory);
        const std::string path = (directory == "/" ? "" : directory) + "/" + found.name;
        // A script's image is the script.
        if (!is_interpreted)
            program.path = path;
        if (is_foreign(*program.file)) {
            std::optional<Record> record = record_of(named);
            if (!record || depth == kInterpreters)
                return program;
            sought = record->path;
            if (record->error)
                return refused(record->error);
            sought = record->target;
            found = volume().walk(*record->directory, record->target, {});
            named = volume().walk(*record->directory, record->target, {.follow_last = false});
            program.after.insert_range(program.after.begin(), std::move(record->program.after));
            program.values.append_range(std::move(record->program.values));
            // A program that is no image is told where it is itself.
            if (!record->is_image && !found.error && found.node)
                program.before = {volume().path(*found.node)};
            continue;
        }
        const std::optional<Interpreted> by = interpreted(*program.file);
        if (!by)
            return program;
        if (depth == kInterpreters || by->interpreter.empty())
            return refused(kNotProgram);
        is_interpreted = true;
        sought = by->interpreter;
        program.before.insert(program.before.begin(), path);
        if (!by->argument.empty())
            program.before.insert(program.before.begin(), by->argument);
        program.before.insert(program.before.begin(), by->interpreter);
        found = volume().walk(volume().root(), by->interpreter, {});
        named = volume().walk(volume().root(), by->interpreter, {.follow_last = false});
    }
}

void say(Program program, Process& process) {
    std::vector<std::string>& arguments = process.arguments;
    // The interpreter is told of the file where the file would be told its own name.
    if (program.before.empty() && !arguments.empty())
        program.before = {arguments.front()};
    if (!arguments.empty())
        arguments.erase(arguments.begin());
    arguments.insert_range(arguments.begin(), std::move(program.after));
    arguments.insert_range(arguments.begin(), std::move(program.before));
    for (Program::Value& given : program.values) {
        const auto had = std::ranges::find(process.variables, given.name,
                                           &std::pair<std::string, std::string>::first);
        if (had == process.variables.end())
            process.variables.emplace_back(std::move(given.name), std::move(given.value));
        else if (given.is_prepended && !had->second.empty())
            had->second = given.value + ":" + had->second;
        else
            had->second = std::move(given.value);
    }
    process.image = std::move(program.path);
    process.file = std::move(program.file);
}

int spawn(Guard& guard, const Start& start) {
    const std::optional<Spawn> how = guest::take<Spawn>(start.how);
    if (!how)
        return kInvalid;
    if (const int error = check_flags(*how))
        return error;
    std::optional<std::vector<std::string>> arguments =
        texts(start.arguments, start.argument_lengths, start.argument_count);
    const std::optional<std::vector<std::string>> variables =
        texts(start.variables, start.variable_lengths, start.variable_count);
    if (!arguments || !variables)
        return kInvalid;

    Process& own = guard.process();
    const Ref<Process> started = new_process();
    Process& next = *started;
    // Until it is begun it is no program: nobody finds it, and what it was given goes with it.
    next.over = true;
    const auto refused = [&](int error) {
        forget_process(next.number);
        return error;
    };
    for (const std::string& variable : *variables) {
        const std::size_t equals = variable.find('=');
        if (equals == 0 || equals == variable.npos)
            return refused(kInvalid);
        next.variables.emplace_back(variable.substr(0, equals), variable.substr(equals + 1));
    }
    if (const int error = give_streams(guard, next, start.streams, how->flags))
        return refused(error);
    if (const int error = give_directories(guard, next, *how))
        return refused(error);
    if (!own.handles.find(Handle::directory, static_cast<Word>(how->work)))
        return refused(kInvalid);
    Ref<HeldUnit> formed;
    if (const int error = give_unit(guard, next, *how, formed))
        return refused(error);

    const files::Name name{static_cast<Word>(how->base), start.path, start.path_length};
    Program program =
        program_at(files::find(guard, name), files::find_for(guard, name, false, false));
    if (program.error)
        return refused(program.error);
    next.arguments = std::move(*arguments);
    say(std::move(program), next);
    next.system = own.system;
    // A preference that is stated goes with the environment, and is what that one carries
    // otherwise.
    if (const Size stated = how->flags & (spawn::balanced | spawn::performance | spawn::economy)) {
        std::erase_if(next.variables,
                      [](const auto& variable) { return variable.first == kPreference; });
        next.variables.emplace_back(kPreference, stated == spawn::performance ? "performance"
                                                 : stated == spawn::economy   ? "economy"
                                                                              : "balanced");
    }
    next.enclosures = own.enclosures;
    next.off_network = own.off_network || (how->flags & spawn::no_network);
    if (how->flags & spawn::confine)
        next.enclosures.push_back(next.number);
    if (how->flags & spawn::bound_lifetime)
        next.bound_to = own.number;

    host::spawn(next.number);
    while (!next.begun)
        if (next.begun_queue.wait(guard, kForever) != Waited::woken) {
            // The caller is over before it was told; what it started is not its caller's any more.
            return kInvalid;
        }
    if (*next.begun)
        return refused(*next.begun);

    if (how->flags & spawn::foreground) {
        const auto* const input = next.handles.find<Stream>(Handle::stream, next.streams[0]);
        Terminal* const terminal = input ? const_cast<Stream*>(input)->terminal() : nullptr;
        if (terminal && terminal->foreground == own.unit)
            terminal->foreground = next.unit;
    }
    if (formed && !guest::give(static_cast<Word>(how->job), own.handles.add(Handle::job, formed)))
        return kInvalid;
    const Word handle = own.handles.add(Handle::process, made<Held>(started, Held::How::started));
    return guest::give(start.out, handle) ? kOk : kInvalid;
}

int start_copy(Guard& guard, Word entry, Word argument, Word stack, Word out) {
    if (!entry || !stack || !out)
        return kInvalid;
    Process& own = guard.process();
    const Ref<Process> started = new_process();
    Process& next = *started;
    next.over = true;  // until it is begun
    const auto refused = [&](int error) {
        // What it holds of the caller's goes at once; its memory was never written.
        next.regions.clear();
        forget_process(next.number);
        return error;
    };
    next.unit = own.unit;
    if (next.unit->memory_limit &&
        memory_of(*next.unit) + own.backing.size() > next.unit->memory_limit)
        return refused(kNoMemory);
    next.enclosures = own.enclosures;
    next.off_network = own.off_network;
    next.bound_to = own.bound_to;
    // The same handles, at the same numbers. What was submitted upon a queue of events writes to
    // the memory it was submitted from, so that queue is the caller's alone.
    next.handles = own.handles;
    next.handles.remove_all(Handle::event);
    std::ranges::copy(own.streams, next.streams);
    next.preopens = own.preopens;
    next.covers = own.covers;
    next.arguments = own.arguments;
    next.variables = own.variables;
    next.image = own.image;
    next.system = own.system;
    next.space = own.space;
    next.backing = own.backing;
    next.backing.all_cleared();  // that is not copied
    next.base = own.base;
    next.end = own.end;
    next.entry = own.entry;
    next.ends = own.ends;
    next.requests = own.requests;
    if (const int error = files::copy_regions(own, next))
        return refused(error);
    next.within = {as_size(entry), argument, as_size(stack)};

    host::copy(next.number);
    while (!next.begun)
        if (next.begun_queue.wait(guard, kForever) != Waited::woken)
            return kInvalid;
    if (*next.begun)
        return refused(*next.begun);
    const Word handle = own.handles.add(Handle::process, made<Held>(started, Held::How::started));
    return guest::give(out, handle) ? kOk : kInvalid;
}

int pipe(Guard& guard, Word reads, Word writes) {
    const Ref<Pipe> pipe = made<Pipe>();
    Handles& handles = guard.process().handles;
    const Word reading = handles.add(Handle::owned_stream, made<PipeEnd>(pipe, false));
    const Word writing = handles.add(Handle::owned_stream, made<PipeEnd>(pipe, true));
    return guest::give(reads, reading) && guest::give(writes, writing) ? kOk : kInvalid;
}

int wait(Guard& guard, Word number, Word status, Word terminated, Size until) {
    const Held* const found = held(guard, number);
    if (!found || found->how == Held::How::itself)
        return kInvalid;
    if (found->how == Held::How::found)
        return kNotSupported;
    const Ref<Process> process = found->process;
    while (!process->over)
        if (process->over_queue.wait(guard, until) != Waited::woken)
            return kAgain;
    if (status && !guest::give(status, std::int32_t{process->status}))
        return kInvalid;
    if (terminated && !guest::give(terminated, std::int32_t{process->terminated}))
        return kInvalid;
    return kOk;
}

int terminate(Guard& guard, Word number) {
    const Held* const found = held(guard, number);
    if (!found || found->how == Held::How::itself)
        return kInvalid;
    if (found->how == Held::How::found)
        return kNotSupported;
    request_end(*Ref(found->process), cause::asked);
    return kOk;
}

Word stop_requested(Guard& guard) {
    Process& process = guard.process();
    if (!process.requests)
        process.requests = memory::take(process, sizeof(std::uint32_t), Space::kUnit, true);
    return static_cast<Word>(process.requests);
}

int end_as_requested(Guard& guard) {
    Process& process = guard.process();
    if (!process.requested)
        return kInvalid;
    end_process(process, process.cause, kByAnother);
    return kOk;
}

int itself(Guard& guard, Word out) {
    Process& process = guard.process();
    const Word handle =
        process.handles.add(Handle::process, made<Held>(Ref(&process), Held::How::itself));
    return guest::give(out, handle) ? kOk : kInvalid;
}

int open_id(Guard& guard, Size id, Word out) {
    Process& own = guard.process();
    Process* const found = id <= std::numeric_limits<unsigned>::max()
                               ? process_of(static_cast<unsigned>(id))
                               : nullptr;
    if (!found || found->over || !sees(own, *found))
        return kNotFound;
    const Word handle = own.handles.add(Handle::process, made<Held>(Ref(found), Held::How::found));
    return guest::give(out, handle) ? kOk : kInvalid;
}

int info(Guard& guard, Word number, std::uint32_t wanted, Word out) {
    const Held* const found = held(guard, number);
    constexpr std::uint32_t kLeast = 8;
    std::uint32_t room = 0;
    if (!found || !out || !host::read(&room, as_size(out), sizeof room) || room < kLeast)
        return kInvalid;
    const Process& process = *found->process;
    ProgramInfo told{};
    told.self_size = room;
    const auto tell = [&](std::uint32_t field, std::size_t end) {
        if ((wanted & field) && end <= room)
            told.present |= field;
        return (told.present & field) != 0;
    };
    if (tell(about::id, 16))
        told.id = process.number;
    if (tell(about::started, 24))
        told.started = process.since;
    if (tell(about::processor, 32))
        told.cpu = time_of(process);
    if (tell(about::ended, 36))
        told.ended = process.over;
    if (tell(about::memory, 56)) {
        told.memory = process.over ? 0 : process.backing.size();
        told.memory_peak = process.backing.most();
    }
    return host::write(as_size(out), &told, std::min<Size>(room, sizeof told)) ? kOk : kInvalid;
}

Word name(Guard& guard, Word number, Word out, Word room) {
    const Held* const found = held(guard, number);
    if (!found)
        return -kInvalid;
    const std::string_view image = found->process->image;
    return guest::copy(image.substr(image.rfind('/') + 1), out, room);
}

int limits(Word grants) {
    return guest::give(grants, kGrants) ? kOk : kInvalid;
}

int preference(const Process& process) {
    for (const auto& [name, value] : process.variables)
        if (name == kPreference)
            return value == "performance" ? 1 : value == "economy" ? 2 : 0;
    return 0;
}

// --- units ---------------------------------------------------------------------------------------

namespace {

// A reference says which volume of memory the unit is of, so that one of another page, or of the
// same after it was loaded again, is known for one of programs that are gone.
Size birth() {
    static const Size when = [] {
        Size some = 0;
        host::random(&some, sizeof some);
        return some;
    }();
    return when;
}

std::string reference_to(const Unit& unit) {
    // Not `std::format', which would make this module four times as large.
    std::array<char, 32> digits;
    const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), birth(), 16).ptr;
    return "web:" + std::string(digits.data(), end) + ":" + std::to_string(unit.number);
}

struct Referred {
    enum class What { nothing, gone, unit } what = What::nothing;
    unsigned number = 0;
};
Referred referred(std::string_view reference) {
    constexpr std::string_view kBegins = "web:";
    if (!reference.starts_with(kBegins))
        return {};
    reference.remove_prefix(kBegins.size());
    Size when = 0;
    unsigned number = 0;
    const char* const end = reference.data() + reference.size();
    const auto first = std::from_chars(reference.data(), end, when, 16);
    if (first.ec != std::errc{} || first.ptr == end || *first.ptr != ':')
        return {};
    const auto second = std::from_chars(first.ptr + 1, end, number);
    if (second.ec != std::errc{} || second.ptr != end)
        return {};
    return {when == birth() ? Referred::What::unit : Referred::What::gone, number};
}

unsigned count_of(unsigned number, const Process* but = nullptr) {
    unsigned count = 0;
    each_process([&](const Process& process) {
        if (process.unit && process.unit->number == number && &process != but)
            ++count;
    });
    return count;
}

int write_reference(const Unit& unit, Word reference, Word room, Word used) {
    const std::string text = reference_to(unit);
    if (used && !guest::give(used, Size{text.size()}))
        return kInvalid;
    if (as_size(room) < text.size())
        return kNoSpace;
    return guest::copy(text, reference, room) < 0 ? kInvalid : kOk;
}

}  // namespace

int enter_unit(Guard& guard, Word at) {
    const std::optional<Word> named = guest::take<Word>(at);
    if (!named)
        return kInvalid;
    Process& process = guard.process();
    if (*named) {
        const HeldUnit* const unit = held_unit(guard, *named);
        if (!unit || !unit->controlled)
            return kInvalid;
        process.unit = unit->unit;
        return kOk;
    }
    const Ref<Unit> unit = new_unit();
    const Word handle = process.handles.add(Handle::job, made<HeldUnit>(unit, true));
    if (!guest::give(at, handle))
        return kInvalid;
    process.unit = unit;
    return kOk;
}

int terminate_unit(Guard& guard, Word number) {
    const HeldUnit* const found = held_unit(guard, number);
    if (!found || !found->controlled)
        return kInvalid;
    end_unit(*Ref(found->unit), cause::ended, kByAnother);
    return kOk;
}

int foreground(Guard& guard, Word stream, Word unit) {
    Process& own = guard.process();
    Terminal* terminal = nullptr;
    for (const Handle kind : {Handle::stream, Handle::owned_stream})
        if (Stream* const found = own.handles.find<Stream>(kind, stream))
            terminal = found->terminal();
    if (!terminal)
        return kInvalid;
    if (unit) {
        const std::optional<Word> named = guest::take<Word>(unit);
        const HeldUnit* const given = named ? held_unit(guard, *named) : nullptr;
        if (!given)
            return kInvalid;
        if (terminal->foreground != own.unit)
            return kPermission;
        terminal->foreground = given->unit;
        return kOk;
    }
    if (terminal->foreground == own.unit)
        return kOk;
    if (terminal->foreground && count_of(terminal->foreground->number))
        return kPermission;
    terminal->foreground = own.unit;
    return kOk;
}

int create_unit(Guard& guard, Word out, Word reference, Word room, Word used) {
    const Ref<Unit> unit = new_unit();
    if (const int error = write_reference(*unit, reference, room, used))
        return error;
    Process& process = guard.process();
    const Word handle = process.handles.add(Handle::job, made<HeldUnit>(unit, true));
    if (!guest::give(out, handle))
        return kInvalid;
    process.unit = unit;
    return kOk;
}

int open_unit(Guard& guard, Word reference, Word length, Word out) {
    constexpr Size kLongest = 256;
    const std::optional<std::string> text = guest::text(reference, length, kLongest);
    if (!text)
        return kInvalid;
    const Referred to = referred(*text);
    if (to.what == Referred::What::nothing)
        return kInvalid;
    // The unit itself, or one that stands for what is gone.
    Ref<Unit> unit;
    if (to.what == Referred::What::unit)
        each_process([&](const Process& process) {
            if (process.unit && process.unit->number == to.number && sees(guard.process(), process))
                unit = process.unit;
        });
    if (!unit) {
        unit = made<Unit>();
        unit->number = to.what == Referred::What::unit ? to.number : 0;
    }
    const Word handle = guard.process().handles.add(Handle::job, made<HeldUnit>(unit, false));
    return guest::give(out, handle) ? kOk : kInvalid;
}

int observe_unit(Guard& guard, Word number, Word reference, Word length, Word state) {
    constexpr Size kLongest = 256;
    const HeldUnit* const found = held_unit(guard, number);
    const std::optional<std::string> text = guest::text(reference, length, kLongest);
    if (!found || !text)
        return kInvalid;
    const Referred to = referred(*text);
    std::uint32_t is = unit::unknown;
    if (to.what == Referred::What::gone)
        is = unit::empty;
    else if (to.what == Referred::What::unit && to.number == found->unit->number)
        is = count_of(to.number) ? unit::occupied : unit::empty;
    return guest::give(state, is) ? kOk : kInvalid;
}

int retire_unit(Guard& guard, Word number, Word reference, Word length, Word continuation,
                Word state) {
    constexpr Size kLongest = 256;
    const HeldUnit* const found = held_unit(guard, number);
    const std::optional<std::string> text = guest::text(reference, length, kLongest);
    const std::optional<ProgramIdentity> next = guest::take<ProgramIdentity>(continuation);
    if (!found || !text || !next)
        return kInvalid;
    const Referred to = referred(*text);
    Process& own = guard.process();
    const Process* const live = next->id <= std::numeric_limits<unsigned>::max()
                                    ? process_of(static_cast<unsigned>(next->id))
                                    : nullptr;
    std::uint32_t is = unit::unknown;
    if (to.what == Referred::What::unit && to.number == found->unit->number && live &&
        !live->over && live->since == next->started && live->unit) {
        own.unit = live->unit;
        is = count_of(to.number) ? unit::occupied : unit::empty;
    }
    return guest::give(state, is) ? kOk : kInvalid;
}

int use_of_unit(Guard& guard, Word number, Word out) {
    const HeldUnit* const found = held_unit(guard, number);
    constexpr std::uint32_t kLeast = 16;
    std::uint32_t room = 0;
    if (!found || !out || !host::read(&room, as_size(out), sizeof room) || room < kLeast)
        return kInvalid;
    const unsigned members = count_of(found->unit->number);
    if (!members)
        return kInvalid;
    // The processor's time is not known here, and what the caller has there is left as it is.
    const JobUsage told{.self_size = room, .members = members, .memory = memory_of(*found->unit)};
    return host::write(as_size(out), &told, kLeast) ? kOk : kInvalid;
}

int limit_unit(Guard& guard, Word number, Size sort, Size value) {
    const HeldUnit* const found = held_unit(guard, number);
    constexpr Size kProcessor = 2;
    if (!found || !found->controlled)
        return kInvalid;
    if (sort == kProcessor)
        return kNotSupported;
    if (sort != unit::limit_memory)
        return kInvalid;
    const Ref<Unit> unit = found->unit;
    unit->memory_limit = value;
    if (value && memory_of(*unit) > value)
        end_unit(*unit, cause::ended, kByLimit);
    return kOk;
}

int members_of_unit(Guard& guard, Word number, Word ids, Word room, Word count) {
    const HeldUnit* const found = held_unit(guard, number);
    if (!found)
        return kInvalid;
    std::vector<Size> all;
    each_process([&](const Process& process) {
        if (process.unit == found->unit)
            all.push_back(process.number);
    });
    const Size size = std::min<Size>(all.size(), as_size(room)) * sizeof(Size);
    if (size && !host::write(as_size(ids), all.data(), size))
        return kInvalid;
    return guest::give(count, Size{all.size()}) ? kOk : kInvalid;
}

int reference_of_unit(Guard& guard, Word number, Word reference, Word room, Word used) {
    const HeldUnit* const found = held_unit(guard, number);
    return found ? write_reference(*found->unit, reference, room, used) : kInvalid;
}

}  // namespace okweb::programs
