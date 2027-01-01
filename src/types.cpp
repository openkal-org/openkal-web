// What types.cppm says in numbers is what openkal's headers say by name.
module;
#include <openkal/abort.h>
#include <openkal/conn.h>
#include <openkal/datagram.h>
#include <openkal/env.h>
#include <openkal/event.h>
#include <openkal/fs.h>
#include <openkal/map.h>
#include <openkal/memory.h>
#include <openkal/process.h>
#include <openkal/random.h>
#include <openkal/region.h>
#include <openkal/space.h>
#include <openkal/stream.h>
#include <openkal/task.h>
#include <openkal/terminal.h>
#include <openkal/time.h>
#include <openkal/timeout.h>
#include <openkal/version.h>

module openkal.web;
import :types;

namespace okweb {

static_assert(kOk == kal_ok);
static_assert(kInvalid == kal_err_invalid);
static_assert(kAgain == kal_err_again);
static_assert(kIo == kal_err_io);
static_assert(kNoMemory == kal_err_no_memory);
static_assert(kNoSpace == kal_err_no_space);
static_assert(kPermission == kal_err_permission);
static_assert(kNotSupported == kal_err_not_supported);
static_assert(kClosed == kal_err_closed);
static_assert(kNotFound == kal_err_not_found);
static_assert(kExists == kal_err_exists);
static_assert(kNotEmpty == kal_err_not_empty);
static_assert(kIsDirectory == kal_err_is_directory);
static_assert(kNotDirectory == kal_err_not_directory);
static_assert(kNotProgram == kal_err_not_program);
static_assert(static_cast<unsigned>(Handle::stream) == KAL_KIND_STREAM);
static_assert(static_cast<unsigned>(Handle::directory) == KAL_KIND_DIR);
static_assert(static_cast<unsigned>(Handle::file) == KAL_KIND_FILE);
static_assert(static_cast<unsigned>(Handle::connection) == KAL_KIND_CONN);
static_assert(static_cast<unsigned>(Handle::listener) == KAL_KIND_LISTENER);
static_assert(static_cast<unsigned>(Handle::process) == KAL_KIND_PROCESS);
static_assert(static_cast<unsigned>(Handle::job) == KAL_KIND_JOB);
static_assert(static_cast<unsigned>(Handle::secret) == KAL_KIND_SECRET);
static_assert(static_cast<unsigned>(Handle::datagram) == KAL_KIND_DATAGRAM);
static_assert(static_cast<unsigned>(Handle::owned_stream) == KAL_KIND_STREAM_OWNED);
static_assert(static_cast<unsigned>(Handle::event) == KAL_KIND_EVENT);
static_assert(kind::absent == kal_node_absent);
static_assert(kind::file == kal_node_file);
static_assert(kind::directory == kal_node_directory);
static_assert(kind::link == kal_node_link);
static_assert(open::read == KAL_OPEN_READ);
static_assert(open::write == KAL_OPEN_WRITE);
static_assert(open::create == KAL_OPEN_CREATE);
static_assert(open::exclusive == KAL_OPEN_EXCLUSIVE);
static_assert(open::truncate == KAL_OPEN_TRUNCATE);
static_assert(open::append == KAL_OPEN_APPEND);
static_assert(open::anonymous == KAL_OPEN_ANONYMOUS);
static_assert(info::kind == KAL_INFO_KIND);
static_assert(info::size == KAL_INFO_SIZE);
static_assert(info::modified == KAL_INFO_MODIFIED);
static_assert(info::writable == KAL_INFO_WRITABLE);
static_assert(info::identity == KAL_INFO_IDENTITY);
static_assert(info::executable == KAL_INFO_EXECUTABLE);
static_assert(info::changed == KAL_INFO_CHANGED);
static_assert(kNoResolve == KAL_FS_NO_RESOLVE);
static_assert(rename::no_replace == KAL_RENAME_NO_REPLACE);
static_assert(rename::keep_access == KAL_RENAME_KEEP_ACCESS);
static_assert(lock::shared == KAL_LOCK_SHARED);
static_assert(lock::exclusive == KAL_LOCK_EXCLUSIVE);
static_assert(lock::wait == KAL_LOCK_WAIT);
static_assert(lock::ask == KAL_LOCK_ASK);
static_assert(rights::read_only == KAL_DIR_READ_ONLY);
static_assert(rights::unchanging == KAL_DIR_UNCHANGING);
static_assert(rights::recorded == KAL_DIR_RECORDED);
static_assert(rights::no_resolve == KAL_DIR_NO_RESOLVE);
static_assert(traits::properties ==
              (KAL_FS_PROP_CASE_SENSITIVE | KAL_FS_PROP_LINKS | KAL_FS_PROP_MODIFIED_TIME |
               KAL_FS_PROP_ATOMIC_RENAME | KAL_FS_PROP_MAKE_LINKS | KAL_FS_PROP_LOCKS |
               KAL_FS_PROP_CAPACITY | KAL_FS_PROP_EXECUTABLE | KAL_FS_PROP_LOCAL_ENDPOINT |
               KAL_FS_PROP_RENAME_NO_REPLACE | KAL_FS_PROP_REMOVE_OPEN | KAL_FS_PROP_RESOLVED_NAME |
               KAL_FS_PROP_ATTENUATE | KAL_FS_PROP_LIST_INFO | KAL_FS_PROP_HARD_LINKS |
               KAL_FS_PROP_LOCK_ASK | KAL_FS_PROP_RENAME_KEEP_ACCESS | KAL_FS_PROP_WRITABLE));
static_assert(traits::read_only == KAL_FS_PROP_READ_ONLY);
static_assert(traits::unchanging == KAL_FS_PROP_UNCHANGING);
static_assert(traits::no_resolve == KAL_FS_PROP_NO_RESOLVE);
static_assert(term::line_edit == KAL_TERM_LINE_EDIT);
static_assert(term::echo == KAL_TERM_ECHO);
static_assert(term::pass_control == KAL_TERM_PASS_CONTROL);
static_assert(term::pass_input == KAL_TERM_PASS_INPUT);
static_assert(term::sequences == KAL_TERM_SEQUENCES);
static_assert(term::pass_output == KAL_TERM_PASS_OUTPUT);
static_assert(term::has_mode == KAL_TERM_PROP_MODE);
static_assert(term::has_size == KAL_TERM_PROP_SIZE);
static_assert(term::interactive == KAL_STREAM_PROP_INTERACTIVE);
static_assert(spawn::bound_lifetime == KAL_SPAWN_BOUND_LIFETIME);
static_assert(spawn::null_streams[0] == KAL_SPAWN_NULL_IN);
static_assert(spawn::null_streams[1] == KAL_SPAWN_NULL_OUT);
static_assert(spawn::null_streams[2] == KAL_SPAWN_NULL_ERR);
static_assert(spawn::confine == KAL_SPAWN_CONFINE);
static_assert(spawn::balanced == KAL_SPAWN_RESOURCES_BALANCED);
static_assert(spawn::performance == KAL_SPAWN_RESOURCES_PERFORMANCE);
static_assert(spawn::economy == KAL_SPAWN_RESOURCES_ECONOMY);
static_assert(spawn::foreground == KAL_SPAWN_FOREGROUND);
static_assert(spawn::no_terminal == KAL_SPAWN_NO_TERMINAL);
static_assert(spawn::no_network == KAL_SPAWN_NO_NETWORK);
static_assert(spawn::starts_images == KAL_SPAWN_STARTS_IMAGES);
static_assert(about::id == KAL_PINFO_ID);
static_assert(about::started == KAL_PINFO_STARTED);
static_assert(about::ended == KAL_PINFO_ENDED);
static_assert(about::memory == KAL_PINFO_MEMORY);
static_assert(kByLimit == KAL_TERMINATED_LIMIT);
static_assert(unit::unknown == KAL_JOB_UNKNOWN);
static_assert(unit::occupied == KAL_JOB_OCCUPIED);
static_assert(unit::empty == KAL_JOB_EMPTY);
static_assert(unit::limit_memory == KAL_JOB_LIMIT_MEMORY);
static_assert(map::write == KAL_MAP_WRITE);
static_assert(map::shared == KAL_MAP_SHARED);
static_assert(map::alignment == KAL_MAP_ALIGNMENT);
static_assert(kRegionCommit == KAL_REGION_COMMIT);
static_assert(interface::task == KAL_IFACE_TASK);
static_assert(interface::time == KAL_IFACE_TIME);
static_assert(interface::region == KAL_IFACE_REGION);
static_assert((interface::provided & ~(KAL_IFACE_CONN | KAL_IFACE_DATAGRAM | KAL_IFACE_EVENT |
                                       KAL_IFACE_PROF | KAL_IFACE_SECRET | KAL_IFACE_SPACE)) ==
              (KAL_IFACE_ABORT | KAL_IFACE_STREAM | KAL_IFACE_MEMORY | KAL_IFACE_ENV |
               KAL_IFACE_TIME | KAL_IFACE_RANDOM | KAL_IFACE_FS | KAL_IFACE_TASK |
               KAL_IFACE_TERMINAL | KAL_IFACE_TIMEOUT | KAL_IFACE_REGION | KAL_IFACE_MAP |
               KAL_IFACE_PROCESS));
static_assert(interface::task_properties ==
              (KAL_TASK_PROP_PREEMPTIVE | KAL_TASK_PROP_PARALLEL | KAL_TASK_PROP_WAIT_TIMEOUT |
               KAL_TASK_PROP_THREAD_LOCAL));
static_assert(interface::time_properties == KAL_TIME_PROP_WALL_AVAILABLE);
static_assert(interface::process == KAL_IFACE_PROCESS);
static_assert(interface::process_properties ==
              (KAL_PROCESS_PROP_TERMINATE | KAL_PROCESS_PROP_STREAM_PASSING |
               KAL_PROCESS_PROP_EXIT_STATUS | KAL_PROCESS_PROP_PIPE | KAL_PROCESS_PROP_GRANT_DIR |
               KAL_PROCESS_PROP_BOUND_LIFETIME | KAL_PROCESS_PROP_JOB |
               KAL_PROCESS_PROP_STOP_REQUESTED | KAL_PROCESS_PROP_OPEN_ID |
               KAL_PROCESS_PROP_JOB_USAGE | KAL_PROCESS_PROP_JOB_LIMIT_HARD |
               KAL_PROCESS_PROP_NULL_STREAMS | KAL_PROCESS_PROP_CONFINE |
               KAL_PROCESS_PROP_JOB_OBSERVE | KAL_PROCESS_PROP_FOREGROUND |
               KAL_PROCESS_PROP_NO_TERMINAL | KAL_PROCESS_PROP_NO_NETWORK |
               KAL_PROCESS_PROP_JOB_MEMBERS | KAL_PROCESS_PROP_CONFINE_PROGRAMS |
               KAL_PROCESS_PROP_STARTS_IMAGES | KAL_PROCESS_PROP_TERMINATE_ASKS));
static_assert(kVersion >= KAL_VERSION);
static_assert(sizeof(NodeInfo) == sizeof(kal_node_info));
static_assert(sizeof(ProgramInfo) == sizeof(kal_program_info));
static_assert(kind::other == kal_node_other);
static_assert(about::processor == KAL_PINFO_CPU);
static_assert(shape::message == KAL_CONN_MESSAGE);
static_assert(shape::handles == KAL_CONN_HANDLES);
static_assert(direction::read == KAL_SHUT_READ);
static_assert(direction::write == KAL_SHUT_WRITE);
static_assert(interface::connection == KAL_IFACE_CONN);
static_assert(interface::datagram == KAL_IFACE_DATAGRAM);
static_assert(interface::event == KAL_IFACE_EVENT);
static_assert(interface::space == KAL_IFACE_SPACE);
static_assert(interface::space_properties == KAL_SPACE_PROP_CLONE_HANDLES);
static_assert((interface::provided & KAL_IFACE_SECRET) != 0);
static_assert(interface::connection_properties ==
              (KAL_CONN_PROP_IPV6 | KAL_CONN_PROP_HALFCLOSE | KAL_CONN_PROP_ADDRESS |
               KAL_CONN_PROP_STREAM_HANDLES));
static_assert(interface::datagram_properties == KAL_DGRAM_PROP_IPV6);
static_assert(interface::event_properties ==
              (KAL_EVENT_PROP_PIPE | KAL_EVENT_PROP_CONN | KAL_EVENT_PROP_FILE |
               KAL_EVENT_PROP_TERMINAL | KAL_EVENT_PROP_EXIT | KAL_EVENT_PROP_MESSAGE |
               KAL_EVENT_PROP_SEND | KAL_EVENT_PROP_WATCH | KAL_EVENT_PROP_WATCH_WRITES));
static_assert(sizeof(Address) == sizeof(kal_endpoint));

}  // namespace okweb
