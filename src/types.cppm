// The words that cross into a program, and what a program is told. Their values are openkal's, and
// types.cpp holds them to its headers: the headers declare functions, which this module defines
// with the types they have in a program, so no interface of it includes them.
export module openkal.web:types;
import std;

export namespace okweb {

// What a program passes and is given. Its pointers are 64 bits wide whatever this module's are.
using Word = std::int64_t;
using Size = std::uint64_t;

// A handle and a word of flags, as a program has them.
constexpr Size as_size(Word word) {
    return static_cast<Size>(word);
}

// A position in a word of them.
constexpr Size at(unsigned position) {
    return Size{1} << position;
}

inline constexpr Size kForever = ~Size{0};

inline constexpr int kOk = 0;
inline constexpr int kInvalid = 1;
inline constexpr int kAgain = 2;
inline constexpr int kIo = 3;
inline constexpr int kNoMemory = 4;
inline constexpr int kNoSpace = 5;
inline constexpr int kPermission = 6;
inline constexpr int kNotSupported = 7;
inline constexpr int kClosed = 8;
inline constexpr int kNotFound = 9;
inline constexpr int kExists = 10;
inline constexpr int kNotEmpty = 11;
inline constexpr int kIsDirectory = 12;
inline constexpr int kNotDirectory = 13;
inline constexpr int kNotProgram = 14;

enum class Handle : std::uint32_t {
    none = 0,
    stream = 1,
    directory = 2,
    file = 3,
    connection = 4,
    listener = 5,
    process = 6,
    job = 7,
    secret = 8,
    datagram = 9,
    owned_stream = 10,
    event = 11,
};

namespace kind {
inline constexpr int absent = 0;
inline constexpr int file = 1;
inline constexpr int directory = 2;
inline constexpr int link = 3;
inline constexpr int other = 4;
}  // namespace kind

namespace open {
inline constexpr Size read = at(0);
inline constexpr Size write = at(1);
inline constexpr Size create = at(2);
inline constexpr Size exclusive = at(3);
inline constexpr Size truncate = at(4);
inline constexpr Size append = at(5);
inline constexpr Size anonymous = at(6);
inline constexpr Size all = read | write | create | exclusive | truncate | append | anonymous;
}  // namespace open

namespace info {
inline constexpr std::uint32_t kind = at(0);
inline constexpr std::uint32_t size = at(1);
inline constexpr std::uint32_t modified = at(2);
inline constexpr std::uint32_t writable = at(3);
inline constexpr std::uint32_t identity = at(4);
inline constexpr std::uint32_t executable = at(5);
inline constexpr std::uint32_t changed = at(6);
}  // namespace info

inline constexpr Size kNoResolve = at(0);

namespace rename {
inline constexpr Size no_replace = at(0);
inline constexpr Size keep_access = at(1);
}  // namespace rename

namespace lock {
inline constexpr Size shared = at(0);
inline constexpr Size exclusive = at(1);
inline constexpr Size wait = at(2);
inline constexpr Size ask = at(3);
}  // namespace lock

namespace rights {
inline constexpr Size read_only = at(0);
inline constexpr Size unchanging = at(1);
inline constexpr Size recorded = at(2);
inline constexpr Size no_resolve = at(3);
}  // namespace rights

namespace traits {
inline constexpr Size properties = at(0) | at(1) | at(2) | at(3) | at(4) | at(5) | at(6) | at(7) |
                                   at(8) | at(9) | at(10) | at(11) | at(12) | at(15) | at(16) |
                                   at(19) | at(21) | at(23);
inline constexpr Size read_only = at(13);
inline constexpr Size unchanging = at(14);
inline constexpr Size no_resolve = at(22);
}  // namespace traits

namespace term {
inline constexpr Size line_edit = at(0);
inline constexpr Size echo = at(1);
inline constexpr Size pass_control = at(2);
inline constexpr Size pass_input = at(3);
inline constexpr Size sequences = at(4);
inline constexpr Size pass_output = at(5);
inline constexpr Size has_mode = at(0);
inline constexpr Size has_size = at(1);
inline constexpr Size interactive = at(0);
}  // namespace term

// How a program is started.
namespace spawn {
inline constexpr Size bound_lifetime = at(0);
inline constexpr Size null_streams[3] = {at(2), at(3), at(4)};
inline constexpr Size confine = at(5);
inline constexpr Size balanced = at(6);
inline constexpr Size performance = at(7);
inline constexpr Size economy = at(8);
inline constexpr Size foreground = at(9);
inline constexpr Size no_terminal = at(10);
inline constexpr Size no_network = at(11);
inline constexpr Size starts_images = at(15);
inline constexpr Size answered = bound_lifetime | null_streams[0] | null_streams[1] |
                                 null_streams[2] | confine | balanced | performance | economy |
                                 foreground | no_terminal | no_network | starts_images;
inline constexpr Size known = answered | at(1) | at(12) | at(13) | at(14);
}  // namespace spawn

namespace about {
inline constexpr std::uint32_t id = at(0);
inline constexpr std::uint32_t started = at(1);
inline constexpr std::uint32_t processor = at(2);
inline constexpr std::uint32_t ended = at(3);
inline constexpr std::uint32_t memory = at(4);
}  // namespace about

// What ended a program that did not end by itself: the number of the cause where it has one, as the
// environments that number them do. Something the unit was held to ends it with `kByLimit'.
namespace cause {
inline constexpr int interrupted = 2;
inline constexpr int illegal = 4;
inline constexpr int aborted = 6;
inline constexpr int arithmetic = 8;
inline constexpr int ended = 9;
inline constexpr int memory = 11;
inline constexpr int asked = 15;
}  // namespace cause
inline constexpr int kByItself = 0;
inline constexpr int kByAnother = 1;
inline constexpr int kByLimit = 2;

namespace unit {
inline constexpr std::uint32_t unknown = 0;
inline constexpr std::uint32_t occupied = 1;
inline constexpr std::uint32_t empty = 2;
inline constexpr Size limit_memory = 1;
}  // namespace unit

// What a connection carries.
namespace shape {
inline constexpr Size message = at(0);
inline constexpr Size handles = at(1);
}  // namespace shape

namespace direction {
inline constexpr int read = 1;
inline constexpr int write = 2;
}  // namespace direction

namespace map {
inline constexpr Size write = at(0);
inline constexpr Size shared = at(1);
inline constexpr Size alignment = 65536;
}  // namespace map

inline constexpr Size kRegionCommit = at(0);

namespace interface {
inline constexpr Size task = at(8);
inline constexpr Size time = at(4);
inline constexpr Size region = at(16);
// What this implementation provides now. An interface that is not here is answered as absent.
inline constexpr Size provided = at(0) | at(1) | at(2) | at(3) | at(4) | at(5) | at(6) | at(8) |
                                 at(10) | at(14) | at(16) | at(15) | at(7) | at(11) | at(12) |
                                 at(13) | at(17) | at(19) | at(21);
inline constexpr Size task_properties = at(0) | at(1) | at(2) | at(3);
inline constexpr Size time_properties = at(0);
inline constexpr Size process = at(7);
inline constexpr Size connection = at(11);
inline constexpr Size datagram = at(12);
inline constexpr Size event = at(21);
inline constexpr Size space = at(13);
// The handles are held by both.
inline constexpr Size space_properties = at(0);
// IPv6, ending one direction, an address, handles beside a stream.
inline constexpr Size connection_properties = at(0) | at(1) | at(2) | at(3);
inline constexpr Size datagram_properties = at(0);
// Pipes, both shapes of connections, files, terminals, ends, sends, watches and writes seen by
// them.
inline constexpr Size event_properties =
    at(0) | at(1) | at(2) | at(3) | at(4) | at(5) | at(6) | at(7) | at(8);
inline constexpr Size process_properties =
    at(0) | at(1) | at(2) | at(3) | at(4) | at(5) | at(6) | at(7) | at(8) | at(10) | at(11) |
    at(13) | at(14) | at(15) | at(17) | at(18) | at(20) | at(23) | at(26) | at(28) | at(29);
inline constexpr Size region_properties = 0;
}  // namespace interface

inline constexpr Size kVersion = 0x1b0008;  // 0.27.8

// The structures a program lays out in its own memory.
struct NodeInfo {
    std::uint32_t self_size;
    std::uint32_t present;
    std::uint64_t size;
    std::uint64_t modified;
    std::uint64_t identity[2];
    std::int32_t kind;
    std::int32_t writable;
    std::int32_t executable;
    std::int32_t reserved;
    std::uint64_t changed;
};

struct DirectoryRights {
    std::uint32_t self_size;
    std::uint32_t reserved;
    std::uint64_t flags;
    std::uint64_t record;
};
static_assert(sizeof(DirectoryRights) == 24);

struct Spawn {
    std::uint64_t base;
    std::uint64_t work;
    std::uint64_t job;
    std::uint64_t grants;
    std::uint64_t grant_count;
    std::uint64_t flags;
};
static_assert(sizeof(Spawn) == 48);

struct Grant {
    std::uint64_t directory;
    std::uint64_t name;
    std::uint64_t length;
};

// The end of a connection at an address; and where one is reached.
struct Address {
    std::uint8_t bytes[24];
    std::uint32_t length;  // of the address: 4 or 16, or 20 with a scope
    std::uint32_t port;
};
static_assert(sizeof(Address) == 32);

struct Place {
    std::uint64_t size;
    std::uint64_t directory;
    std::uint64_t name;
    std::uint64_t length;
    std::uint64_t address;
};
static_assert(sizeof(Place) == 40);

struct Message {
    std::uint64_t size;
    std::uint64_t bytes;
    std::uint64_t length;
    std::uint64_t handles;
    std::uint64_t count;
};
static_assert(sizeof(Message) == 40);

struct Carried {
    std::uint64_t kind;
    std::uint64_t handle;
};

struct Completion {
    std::uint64_t size;
    std::uint64_t tag;
    std::int64_t result;
    std::uint64_t word;
    std::uint64_t count;
};
static_assert(sizeof(Completion) == 40);

struct ProgramInfo {
    std::uint32_t self_size;
    std::uint32_t present;
    std::uint64_t id;
    std::uint64_t started;
    std::uint64_t cpu;
    std::uint32_t ended;
    std::uint32_t reserved;
    std::uint64_t memory;
    std::uint64_t memory_peak;
    std::uint64_t faults_minor;
    std::uint64_t faults_major;
};

struct ProgramIdentity {
    std::uint64_t id;
    std::uint64_t started;
};

struct JobUsage {
    std::uint32_t self_size;
    std::uint32_t members;
    std::uint64_t memory;
    std::uint64_t cpu;
};

struct MemoryStatus {
    std::uint32_t self_size;
    std::uint32_t present;
    std::uint64_t total;
    std::uint64_t available;
};

}  // namespace okweb
