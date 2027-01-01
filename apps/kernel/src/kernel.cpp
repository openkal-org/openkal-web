// What the page calls, by the names it has in the module. A text or a block of bytes is an address
// in this module's memory and a length.
import std;
import openkal.web;
import openkal.web.names;

using namespace okweb;

extern "C" {

[[gnu::used]] void* page_take(std::size_t size) {
    return std::malloc(size);
}
[[gnu::used]] void page_give_back(void* bytes) {
    std::free(bytes);
}

[[gnu::used]] void page_volume_limit(double bytes) {
    names::link();
    const Outside lock;
    volume().limit(static_cast<Size>(bytes));
}
// The volume that is kept, by the worker that has its file: what is there is read, and that worker
// then runs until it is told to finish.
[[gnu::used]] int page_store_open(double most) {
    names::link();
    return store().open(host::medium(), static_cast<Size>(most), true);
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

[[gnu::used]] unsigned page_new_file(int executable) {
    return page::new_file(executable != 0);
}
[[gnu::used]] int page_add_to_file(unsigned file, const void* bytes, std::size_t size) {
    return page::add_to_file(file, {bytes, size});
}
[[gnu::used]] int page_name_file(unsigned file, const char* path, std::size_t size) {
    return page::name_file(file, {path, size});
}
[[gnu::used]] int page_open_file(const char* path, std::size_t size) {
    return page::open_file({path, size});
}
[[gnu::used]] double page_length_of(unsigned file) {
    return static_cast<double>(page::length_of(file));
}
[[gnu::used]] double page_read_file(unsigned file, double offset, void* to, std::size_t size) {
    return static_cast<double>(page::read_file(file, static_cast<Size>(offset), to, size));
}
[[gnu::used]] void page_close_file(unsigned file) {
    page::close_file(file);
}
[[gnu::used]] int page_put_link(const char* path, std::size_t path_size, const char* target,
                                std::size_t size) {
    return page::put_link({path, path_size}, {target, size});
}
[[gnu::used]] int page_put_directory(const char* path, std::size_t size) {
    return page::put_directory({path, size});
}
[[gnu::used]] int page_rename(const char* from, std::size_t from_size, const char* to,
                              std::size_t size) {
    return page::rename({from, from_size}, {to, size});
}
[[gnu::used]] int page_remove(const char* path, std::size_t size) {
    return page::remove({path, size});
}
[[gnu::used]] double page_file_size(const char* path, std::size_t size) {
    return static_cast<double>(page::file_size({path, size}));
}

[[gnu::used]] unsigned page_new_outlet() {
    return page::new_outlet();
}
[[gnu::used]] unsigned page_new_terminal(unsigned columns, unsigned rows) {
    return page::new_terminal(columns, rows);
}
[[gnu::used]] std::size_t page_output(void* to, std::size_t room, unsigned* outlet) {
    return page::output(to, room, *outlet);
}
[[gnu::used]] void page_taken(unsigned outlet, std::size_t size) {
    page::taken(outlet, size);
}
[[gnu::used]] unsigned page_new_inlet() {
    return page::new_inlet();
}
[[gnu::used]] void page_given(unsigned stream, const void* bytes, std::size_t size) {
    page::given(stream, {bytes, size});
}
[[gnu::used]] void page_resized(unsigned terminal, unsigned columns, unsigned rows) {
    page::resized(terminal, columns, rows);
}
[[gnu::used]] void page_close(unsigned stream) {
    page::close(stream);
}

[[gnu::used]] void page_secrets(int there) {
    page::secrets(there != 0);
}
[[gnu::used]] std::size_t page_secret_asked(unsigned number, char* to, std::size_t room) {
    return page::secret_asked(number, to, room);
}
[[gnu::used]] void page_secret_answer(unsigned number, int error, char* bytes, std::size_t size) {
    page::secret_answer(number, error, {bytes, size});
}

[[gnu::used]] void page_network(int there) {
    page::outside(there != 0);
}
[[gnu::used]] int page_way(unsigned way, Address* to) {
    const page::Way found = page::way(way);
    *to = found.to;
    return static_cast<int>(found.state);
}
[[gnu::used]] void page_way_opened(unsigned way, int error, const Address* local) {
    page::way_opened(way, error, *local);
}
[[gnu::used]] int page_way_take(unsigned way, void* to, std::size_t room) {
    return page::way_take(way, to, room);
}
[[gnu::used]] std::size_t page_way_give(unsigned way, const void* bytes, std::size_t size) {
    return page::way_give(way, {bytes, size});
}
[[gnu::used]] void page_way_finished(unsigned way) {
    page::way_finished(way);
}
[[gnu::used]] void page_way_end(unsigned way) {
    page::way_end(way);
}
[[gnu::used]] int page_way_unheard(unsigned way) {
    return page::way_unheard(way);
}
[[gnu::used]] int page_way_letter(unsigned way, void* to, std::size_t room, Address* address) {
    return page::way_letter(way, to, room, *address);
}
[[gnu::used]] void page_way_came(unsigned way, const void* bytes, std::size_t size,
                                 const Address* from) {
    page::way_came(way, {bytes, size}, *from);
}

[[gnu::used]] unsigned page_new_program() {
    return page::new_program();
}
[[gnu::used]] void page_argument(unsigned program, const char* value, std::size_t size) {
    page::argument(program, {value, size});
}
[[gnu::used]] void page_variable(unsigned program, const char* name, std::size_t name_size,
                                 const char* value, std::size_t size) {
    page::variable(program, {name, name_size}, {value, size});
}
[[gnu::used]] void page_directory(unsigned program, const char* name, std::size_t name_size,
                                  const char* path, std::size_t size) {
    page::directory(program, {name, name_size}, {path, size});
}
[[gnu::used]] void page_image(unsigned program, const char* name, std::size_t size) {
    page::image(program, {name, size});
}
[[gnu::used]] int page_file(unsigned program, const char* path, std::size_t size) {
    return page::file(program, {path, size});
}
[[gnu::used]] void page_stream(unsigned program, unsigned which, unsigned outlet) {
    page::stream(program, which, outlet);
}
[[gnu::used]] unsigned page_begin(unsigned program, double base, double end, double entry,
                                  double limit) {
    return page::begin(program, static_cast<Size>(base), static_cast<Size>(end),
                       static_cast<Size>(entry), static_cast<Size>(limit));
}
[[gnu::used]] unsigned page_begin_copy(unsigned program) {
    return page::begin_copy(program);
}
[[gnu::used]] void page_unclean(unsigned program, double from, double to) {
    page::unclean(program, static_cast<Size>(from), static_cast<Size>(to));
}
[[gnu::used]] void page_end(unsigned program) {
    page::end(program);
}
// Where the first part begins that may hold something, and where it ends; the same where none is.
[[gnu::used]] double page_written_from(unsigned program, double from) {
    return static_cast<double>(page::written_memory(program, static_cast<Size>(from)).begin);
}
[[gnu::used]] double page_written_to(unsigned program, double from) {
    return static_cast<double>(page::written_memory(program, static_cast<Size>(from)).end());
}
[[gnu::used]] void page_forget(unsigned program) {
    page::forget(program);
}

[[gnu::used]] double page_program_file_size(unsigned program) {
    return static_cast<double>(page::program_file_size(program));
}
[[gnu::used]] double page_program_file_identity(unsigned program) {
    return static_cast<double>(page::program_file_identity(program));
}
[[gnu::used]] double page_program_file_changed(unsigned program) {
    return static_cast<double>(page::program_file_changed(program));
}
[[gnu::used]] double page_read_program_file(unsigned program, double offset, void* to,
                                            std::size_t size) {
    return static_cast<double>(
        page::read_program_file(program, static_cast<Size>(offset), to, size));
}
[[gnu::used]] std::size_t page_translations(unsigned program, char* to, std::size_t room) {
    return page::translations(program, to, room);
}
[[gnu::used]] std::size_t page_started_as(unsigned program, char* to, std::size_t room) {
    return page::started_as(program, to, room);
}
[[gnu::used]] std::size_t page_led_to(unsigned program, char* to, std::size_t room) {
    return page::led_to(program, to, room);
}
[[gnu::used]] void page_refused(unsigned program, int error) {
    page::refused(program, error);
}
[[gnu::used]] void page_requested(unsigned program) {
    page::requested(program);
}

[[gnu::used]] void page_run(unsigned task) {
    page::run(task);
}
[[gnu::used]] void page_over(unsigned task) {
    page::over(task);
}
[[gnu::used]] void page_failed(unsigned task, int cause) {
    page::failed(task, cause);
}
[[gnu::used]] int page_is_broken() {
    return page::is_broken();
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
    page::retire(task);
}

}  // extern "C"
