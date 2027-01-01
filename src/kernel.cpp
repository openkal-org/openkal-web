// What the page calls, by the names it has in the module. A text or a block of bytes is an address
// in this module's memory and a length.
import std;
import okal;
import okal.names;

using namespace okal;

extern "C" {

[[gnu::used]] void* page_take(std::size_t size) {
    return std::malloc(size);
}
[[gnu::used]] void page_give_back(void* bytes) {
    std::free(bytes);
}

// openkal's functions: the address of each one's name, and its place in the module's table. Of two
// words each, and so many.
[[gnu::used]] const names::Name* page_names() {
    return names::kAll.data();
}
[[gnu::used]] std::size_t page_name_count() {
    return names::kAll.size();
}

[[gnu::used]] void page_volume_limit(double bytes) {
    const Outside lock;
    volume().limit(static_cast<Size>(bytes));
}
// The volume that is kept, by the worker that has its file: what is there is read, and that worker
// then runs until it is told to finish. With the name of a snapshot it is the volume as it was
// then.
[[gnu::used]] int page_store_open(double most, const char* from, std::size_t size) {
    return store().open(port::medium(), static_cast<Size>(most), true, {from, size});
}
[[gnu::used]] void page_store_run() {
    store().run();
}
[[gnu::used]] void page_store_finish() {
    store().finish();
}
// Asks for everything so far to be written, and says which asking this is; how far that is, and
// what came of it.
[[gnu::used]] double page_store_ask() {
    const Outside lock;
    return static_cast<double>(store().ask());
}
[[gnu::used]] double page_store_settled() {
    const Outside lock;
    return static_cast<double>(store().settled());
}
[[gnu::used]] int page_store_refusal() {
    const Outside lock;
    return store().refusal();
}

[[gnu::used]] int page_take_snapshot(const char* name, std::size_t size) {
    return control::take_snapshot({name, size});
}
[[gnu::used]] int page_remove_snapshot(const char* name, std::size_t size) {
    return control::remove_snapshot({name, size});
}
// The length of its name, and the milliseconds since 1970 when it was taken.
[[gnu::used]] std::size_t page_snapshot(unsigned number, char* to, std::size_t room,
                                        double* taken) {
    Size at = 0;
    const std::size_t size = control::snapshot(number, to, room, at);
    *taken = static_cast<double>(at / 1'000'000);
    return size;
}

[[gnu::used]] unsigned page_new_file(int executable) {
    return control::new_file(executable != 0);
}
[[gnu::used]] int page_add_to_file(unsigned file, const void* bytes, std::size_t size) {
    return control::add_to_file(file, {bytes, size});
}
[[gnu::used]] int page_name_file(unsigned file, const char* path, std::size_t size) {
    return control::name_file(file, {path, size});
}
[[gnu::used]] int page_open_file(const char* path, std::size_t size) {
    return control::open_file({path, size});
}
[[gnu::used]] double page_length_of(unsigned file) {
    return static_cast<double>(control::length_of(file));
}
[[gnu::used]] double page_read_file(unsigned file, double offset, void* to, std::size_t size) {
    return static_cast<double>(control::read_file(file, static_cast<Size>(offset), to, size));
}
[[gnu::used]] void page_close_file(unsigned file) {
    control::close_file(file);
}
[[gnu::used]] int page_put_link(const char* path, std::size_t path_size, const char* target,
                                std::size_t size) {
    return control::put_link({path, path_size}, {target, size});
}
[[gnu::used]] int page_put_directory(const char* path, std::size_t size) {
    return control::put_directory({path, size});
}
[[gnu::used]] int page_rename(const char* from, std::size_t from_size, const char* to,
                              std::size_t size) {
    return control::rename({from, from_size}, {to, size});
}
[[gnu::used]] int page_remove(const char* path, std::size_t size) {
    return control::remove({path, size});
}
[[gnu::used]] double page_file_size(const char* path, std::size_t size) {
    return static_cast<double>(control::file_size({path, size}));
}

[[gnu::used]] unsigned page_new_outlet() {
    return control::new_outlet();
}
[[gnu::used]] unsigned page_new_terminal(unsigned columns, unsigned rows) {
    return control::new_terminal(columns, rows);
}
[[gnu::used]] std::size_t page_output(void* to, std::size_t room, unsigned* outlet) {
    return control::output(to, room, *outlet);
}
[[gnu::used]] void page_taken(unsigned outlet, std::size_t size) {
    control::taken(outlet, size);
}
[[gnu::used]] unsigned page_new_inlet() {
    return control::new_inlet();
}
[[gnu::used]] void page_given(unsigned stream, const void* bytes, std::size_t size) {
    control::given(stream, {bytes, size});
}
[[gnu::used]] void page_resized(unsigned terminal, unsigned columns, unsigned rows) {
    control::resized(terminal, columns, rows);
}
[[gnu::used]] void page_close(unsigned stream) {
    control::close(stream);
}

[[gnu::used]] void page_secrets(int there) {
    control::secrets(there != 0);
}
[[gnu::used]] std::size_t page_secret_asked(unsigned number, char* to, std::size_t room) {
    return control::secret_asked(number, to, room);
}
[[gnu::used]] void page_secret_answer(unsigned number, int error, char* bytes, std::size_t size) {
    control::secret_answer(number, error, {bytes, size});
}

[[gnu::used]] void page_network(int there) {
    control::outside(there != 0);
}
[[gnu::used]] int page_way(unsigned way, Address* to) {
    const control::Way found = control::way(way);
    *to = found.to;
    return static_cast<int>(found.state);
}
[[gnu::used]] void page_way_opened(unsigned way, int error, const Address* local) {
    control::way_opened(way, error, *local);
}
[[gnu::used]] int page_way_take(unsigned way, void* to, std::size_t room) {
    return control::way_take(way, to, room);
}
[[gnu::used]] std::size_t page_way_give(unsigned way, const void* bytes, std::size_t size) {
    return control::way_give(way, {bytes, size});
}
[[gnu::used]] void page_way_finished(unsigned way) {
    control::way_finished(way);
}
[[gnu::used]] void page_way_end(unsigned way) {
    control::way_end(way);
}
[[gnu::used]] int page_way_unheard(unsigned way) {
    return control::way_unheard(way);
}
[[gnu::used]] int page_way_letter(unsigned way, void* to, std::size_t room, Address* address) {
    return control::way_letter(way, to, room, *address);
}
[[gnu::used]] void page_way_came(unsigned way, const void* bytes, std::size_t size,
                                 const Address* from) {
    control::way_came(way, {bytes, size}, *from);
}

[[gnu::used]] unsigned page_new_program() {
    const unsigned program = control::new_program();
    constexpr std::string_view kName = "web";
    control::system(program, {kName.data(), kName.size()});
    return program;
}
[[gnu::used]] void page_argument(unsigned program, const char* value, std::size_t size) {
    control::argument(program, {value, size});
}
[[gnu::used]] void page_variable(unsigned program, const char* name, std::size_t name_size,
                                 const char* value, std::size_t size) {
    control::variable(program, {name, name_size}, {value, size});
}
[[gnu::used]] void page_directory(unsigned program, const char* name, std::size_t name_size,
                                  const char* path, std::size_t size) {
    control::directory(program, {name, name_size}, {path, size});
}
[[gnu::used]] void page_image(unsigned program, const char* name, std::size_t size) {
    control::image(program, {name, size});
}
[[gnu::used]] int page_file(unsigned program, const char* path, std::size_t size) {
    return control::file(program, {path, size});
}
[[gnu::used]] void page_stream(unsigned program, unsigned which, unsigned outlet) {
    control::stream(program, which, outlet);
}
[[gnu::used]] unsigned page_begin(unsigned program, double base, double end, double entry,
                                  double limit) {
    return control::begin(program, static_cast<Size>(base), static_cast<Size>(end),
                          static_cast<Size>(entry), static_cast<Size>(limit));
}
[[gnu::used]] unsigned page_begin_copy(unsigned program) {
    return control::begin_copy(program);
}
[[gnu::used]] void page_unclean(unsigned program, double from, double to) {
    control::unclean(program, static_cast<Size>(from), static_cast<Size>(to));
}
[[gnu::used]] void page_end(unsigned program) {
    control::end(program);
}
// Where the first part begins that may hold something, and where it ends; the same where none is.
[[gnu::used]] double page_written_from(unsigned program, double from) {
    return static_cast<double>(control::written_memory(program, static_cast<Size>(from)).begin);
}
[[gnu::used]] double page_written_to(unsigned program, double from) {
    return static_cast<double>(control::written_memory(program, static_cast<Size>(from)).end());
}
[[gnu::used]] void page_forget(unsigned program) {
    control::forget(program);
}

[[gnu::used]] double page_program_file_size(unsigned program) {
    return static_cast<double>(control::program_file_size(program));
}
[[gnu::used]] double page_program_file_identity(unsigned program) {
    return static_cast<double>(control::program_file_identity(program));
}
[[gnu::used]] double page_program_file_changed(unsigned program) {
    return static_cast<double>(control::program_file_changed(program));
}
[[gnu::used]] double page_read_program_file(unsigned program, double offset, void* to,
                                            std::size_t size) {
    return static_cast<double>(
        control::read_program_file(program, static_cast<Size>(offset), to, size));
}
// What has the next name in a directory: see `entry_after'.
struct Entry {
    double kind, size, modified;
};
[[gnu::used]] std::size_t page_entry_after(const char* directory, std::size_t directory_size,
                                           const char* name, std::size_t name_size, char* to,
                                           std::size_t room, Entry* entry) {
    control::Entry found{};
    const std::size_t size =
        control::entry_after({directory, directory_size}, {name, name_size}, to, room, found);
    *entry = {static_cast<double>(found.kind), static_cast<double>(found.size),
              static_cast<double>(found.modified)};
    return size;
}
[[gnu::used]] int page_touch(const char* path, std::size_t size) {
    return control::touch({path, size});
}
[[gnu::used]] std::size_t page_translations(unsigned program, char* to, std::size_t room) {
    return control::translations(program, to, room);
}
[[gnu::used]] std::size_t page_started_as(unsigned program, char* to, std::size_t room) {
    return control::started_as(program, to, room);
}
[[gnu::used]] std::size_t page_led_to(unsigned program, char* to, std::size_t room) {
    return control::led_to(program, to, room);
}
[[gnu::used]] int page_refused(unsigned program, int error) {
    return control::refused(program, error);
}
[[gnu::used]] void page_requested(unsigned program) {
    control::requested(program);
}

[[gnu::used]] void page_run(unsigned task) {
    control::run(task);
}
[[gnu::used]] void page_over(unsigned task) {
    control::over(task);
}
[[gnu::used]] void page_failed(unsigned task, int cause) {
    control::failed(task, cause);
}
[[gnu::used]] int page_is_broken() {
    return control::is_broken();
}
// The same for a worker that carries a task's calls on, as the so manyth: until it is not needed,
// and what is said once it is out of the program's code, by itself, by leaving or by a cause.
[[gnu::used]] void page_carry_on(unsigned slot, unsigned level) {
    tasks::carry_on(slot, level);
}
[[gnu::used]] void page_helper_left(unsigned slot, unsigned level, int cause) {
    tasks::helper_left(slot, level, cause);
}
[[gnu::used]] void page_deeper(std::int64_t call) {
    tasks::deeper(static_cast<Size>(call));
}
[[gnu::used]] void page_retire(unsigned task) {
    control::retire(task);
}

}  // extern "C"
