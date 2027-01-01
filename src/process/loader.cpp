module openkal.web;
import std;
import :guest;
import :host;
import :loader;
import :process;
import :types;

namespace okweb::loader {

namespace {

// ELF of 64 bits, as much of it as is read here.
struct Header {
    std::uint8_t identification[16];
    std::uint16_t type;
    std::uint16_t machine;
    std::uint32_t version;
    std::uint64_t entry;
    std::uint64_t segments;
    std::uint64_t sections;
    std::uint32_t flags;
    std::uint16_t size;
    std::uint16_t segment_size;
    std::uint16_t segment_count;
    std::uint16_t section_size;
    std::uint16_t section_count;
    std::uint16_t section_names;
};
static_assert(sizeof(Header) == 64);

struct Segment {
    std::uint32_t type;
    std::uint32_t flags;
    std::uint64_t offset;
    std::uint64_t address;
    std::uint64_t physical;
    std::uint64_t file_size;
    std::uint64_t memory_size;
    std::uint64_t alignment;
};
static_assert(sizeof(Segment) == 56);

struct Dynamic {
    std::uint64_t tag;
    std::uint64_t value;
};

struct Note {
    std::uint32_t name_size;
    std::uint32_t size;
    std::uint32_t type;
};

template <class Kind>
std::optional<Kind> at(Size address) {
    return guest::take<Kind>(static_cast<Word>(address));
}

constexpr std::uint32_t kDynamic = 2;
constexpr std::uint32_t kNote = 4;

void read_dynamic(Size base, Size address, Headers& found) {
    for (Size entry = address;; entry += sizeof(Dynamic)) {
        const std::optional<Dynamic> item = at<Dynamic>(entry);
        if (!item || item->tag == 0)
            return;
        switch (item->tag) {
            case 25:
                found.initialisers = base + item->value;
                break;
            case 27:
                found.initialisers_size = item->value;
                break;
            case 26:
                found.finalisers = base + item->value;
                break;
            case 28:
                found.finalisers_size = item->value;
                break;
            default:
                break;
        }
    }
}

void read_notes(Size address, Size size, Headers& found) {
    const auto padded = [](Size length) { return (length + 3) / 4 * 4; };
    for (Size end = address + size; address + sizeof(Note) <= end;) {
        const std::optional<Note> note = at<Note>(address);
        if (!note)
            return;
        const Size name = address + sizeof(Note);
        const Size body = name + padded(note->name_size);
        const std::optional<std::string> owner =
            guest::text(static_cast<Word>(name), note->name_size, 64);
        constexpr std::uint32_t kRequirements = 1;
        constexpr Size kPositions = 8;
        if (owner && owner->starts_with("OPENKAL") && note->type == kRequirements)
            if (const auto needs = at<std::uint64_t>(body + kPositions))
                found.needs = *needs;
        address = body + padded(note->size);
    }
}

// Functions of the image, by their addresses in a table of it.
void call_each(Size table, Size size, bool last_first, Size stack) {
    const Size count = size / sizeof(Size);
    for (Size index = 0; index < count; ++index) {
        const Size place = last_first ? count - 1 - index : index;
        const std::optional<Size> function = at<Size>(table + place * sizeof(Size));
        if (function && *function)
            host::enter(*function, 0, 0, stack);
    }
}

}  // namespace

std::optional<Headers> headers(Size base) {
    const std::optional<Header> header = at<Header>(base);
    if (!header || std::memcmp(header->identification, "\177ELF", 4) != 0)
        return std::nullopt;
    Headers found{.at = base + header->segments, .count = header->segment_count};
    for (unsigned index = 0; index < found.count; ++index) {
        const std::optional<Segment> segment = at<Segment>(found.at + index * sizeof(Segment));
        if (!segment)
            return std::nullopt;
        if (segment->type == kDynamic)
            read_dynamic(base, base + segment->address, found);
        if (segment->type == kNote)
            read_notes(base + segment->address, segment->memory_size, found);
    }
    return found;
}

void run(Size stack) {
    Size base = 0;
    Size entry = 0;
    {
        Guard guard;
        base = guard.process().base;
        entry = guard.process().entry;
    }
    const std::optional<Headers> found = headers(base);
    if (found)
        call_each(found->initialisers, found->initialisers_size, false, stack);
    const Word status = host::enter(entry, 0, 0, stack);
    exit(static_cast<int>(status), stack);
}

void exit(int status, Size stack) {
    Size base = 0;
    std::vector<Size> ends;
    {
        Guard guard;
        base = guard.process().base;
        // Taken, so that an end that is asked for while the program ends does not begin again.
        ends = std::exchange(guard.process().ends, {});
    }
    struct Ends {
        std::uint64_t size;
        std::uint64_t task;
        std::uint64_t program;
    };
    for (const Size address : ends | std::views::reverse) {
        const std::optional<Ends> asked = at<Ends>(address);
        if (asked && asked->size >= sizeof(Ends) && asked->program)
            host::enter(asked->program, 0, 0, stack);
    }
    if (const std::optional<Headers> found = headers(base))
        call_each(found->finalisers, found->finalisers_size, true, stack);
    {
        Guard guard;
        end_process(guard.process(), status, kByItself);
    }
    host::leave();
}

void at_end(Guard& guard, Word ends) {
    if (ends)
        guard.process().ends.push_back(as_size(ends));
}

int each(Word callback, Word context, Size stack) {
    struct Entry {
        std::uint64_t size;
        std::uint64_t image;
        std::uint64_t base;
        std::uint64_t headers;
        std::uint32_t count;
        std::uint32_t flags;
        std::uint64_t name;
        std::uint64_t arrived;
        std::uint64_t left;
    };
    static_assert(sizeof(Entry) == 64);
    Entry entry{.size = sizeof(Entry), .flags = 1, .arrived = 1};
    std::string name;
    {
        Guard guard;
        entry.image = entry.base = guard.process().base;
        name = guard.process().image;
    }
    if (const std::optional<Headers> found = headers(entry.base)) {
        entry.headers = found->at;
        entry.count = found->count;
    }
    // The entry and the name lie on the caller's stack for as long as the call takes.
    constexpr Size kAligned = 16;
    name.push_back('\0');
    const Size name_at = (stack - name.size()) / kAligned * kAligned;
    const Size entry_at = name_at - sizeof(Entry);
    entry.name = name_at;
    if (!host::write(name_at, name.data(), name.size()) ||
        !host::write(entry_at, &entry, sizeof entry))
        return -1;
    return static_cast<int>(
        host::enter(as_size(callback), static_cast<Word>(entry_at), context, entry_at));
}

}  // namespace okweb::loader
