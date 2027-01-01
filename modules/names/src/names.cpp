// The names a translated program asks for. Each has the one type every import of a module of okbc
// has: the first eight arguments, a pointer or a number in each, and the stack pointer. What the
// call does not have is not named here, and is not to be read.
module openkal.web.names;
import std;
import openkal.web;

using namespace okweb;

namespace {

// A stream by its number: a program's own, the end of a pipe, or an open file's.
Ref<Stream> stream_of(Guard& guard, Word number) {
    const Handles& handles = guard.process().handles;
    for (const Handle kind :
         {Handle::stream, Handle::file, Handle::owned_stream, Handle::connection})
        if (Stream* const stream = handles.find<Stream>(kind, number))
            return Ref(stream);
    return {};
}

Terminal* terminal_of(Guard& guard, Word number) {
    const Ref<Stream> stream = stream_of(guard, number);
    return stream ? stream->terminal() : nullptr;
}

Word standard_stream(unsigned which) {
    Guard guard;
    return guard.process().streams[which];
}

Word read(Word number, Word to, Word size, Size nanoseconds) {
    Guard guard;
    const Ref<Stream> stream = stream_of(guard, number);
    if (!stream)
        return -kInvalid;
    return stream->read(guard, as_size(to), as_size(size), deadline(nanoseconds));
}

Word write(Word number, Word from, Word size, Size nanoseconds) {
    Guard guard;
    const Ref<Stream> stream = stream_of(guard, number);
    if (!stream)
        return -kInvalid;
    return stream->write(guard, as_size(from), as_size(size), deadline(nanoseconds));
}

void close(Handle kind, Word number) {
    Guard guard;
    if (kind == Handle::stream)
        return;
    Handles& handles = guard.process().handles;
    if (!handles.find(kind, number))
        return;
    // What was submitted upon it is cancelled, in every queue there is.
    for (Events* const events : handles.all<Events>(Handle::event))
        events->released(number);
    handles.remove(kind, number);
}

Size limit_of(Word nanoseconds) {
    return nanoseconds ? as_size(nanoseconds) : kForever;
}

Word properties(Size of) {
    switch (of) {
        case interface::task:
            return static_cast<Word>(interface::task_properties);
        case interface::time:
            return static_cast<Word>(interface::time_properties);
        case interface::process:
            return static_cast<Word>(interface::process_properties);
        case interface::connection:
            return static_cast<Word>(interface::connection_properties);
        case interface::datagram:
            return static_cast<Word>(interface::datagram_properties);
        case interface::event:
            return static_cast<Word>(interface::event_properties);
        case interface::space:
            return static_cast<Word>(interface::space_properties);
        case interface::region:
            return static_cast<Word>(interface::region_properties);
        default:
            return 0;
    }
}

}  // namespace

void okweb::names::link() {}

extern "C" {

// --- version ---

[[gnu::used]] Word kal_version(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(kVersion);
}
[[gnu::used]] Word kal_interfaces(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(interface::provided);
}
[[gnu::used]] Word kal_props(Word of, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(as_size(of));
}

// --- abort ---

[[gnu::used]] Word kal_abort(Word message, Word length, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    constexpr Size kMessage = 65536;
    if (const Ref<Stream> errors = stream_of(guard, guard.process().streams[2]))
        errors->write(guard, as_size(message), std::min(as_size(length), kMessage), deadline(0));
    end_process(guard.process(), cause::aborted, kByAnother);
    return 0;
}
[[gnu::used]] Word kal_exit(Word status, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    end_process(guard.process(), static_cast<int>(status), kByItself);
    return 0;
}

// --- stream ---

[[gnu::used]] Word kal_stdin(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return standard_stream(0);
}
[[gnu::used]] Word kal_stdout(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return standard_stream(1);
}
[[gnu::used]] Word kal_stderr(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return standard_stream(2);
}
[[gnu::used]] Word kal_stream_read(Word stream, Word to, Word size, Word, Word, Word, Word, Word,
                                   Word) {
    return read(stream, to, size, kForever);
}
[[gnu::used]] Word kal_stream_write(Word stream, Word from, Word size, Word, Word, Word, Word, Word,
                                    Word) {
    return write(stream, from, size, kForever);
}
[[gnu::used]] Word kal_stream_flush(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    const Ref<Stream> stream = stream_of(guard, number);
    return stream ? stream->flush(guard) : kInvalid;
}
[[gnu::used]] Word kal_stream_props(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return terminal_of(guard, number) ? static_cast<Word>(term::interactive) : 0;
}
[[gnu::used]] Word kal_stream_of(Word, Word number, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return stream_of(guard, number) ? number : 0;
}
[[gnu::used]] Word kal_close(Word kind, Word number, Word, Word, Word, Word, Word, Word, Word) {
    if (as_size(kind) <= static_cast<Size>(Handle::event))
        close(static_cast<Handle>(kind), number);
    return 0;
}

// --- memory ---

[[gnu::used]] Word kal_alloc(Word size, Word alignment, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return memory::allocate(guard, size, alignment);
}
[[gnu::used]] Word kal_free(Word address, Word size, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    memory::release(guard, address, size);
    return 0;
}
[[gnu::used]] Word kal_memory_granularity(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(memory::kGranularity);
}
[[gnu::used]] Word kal_memory_info(Word out, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return memory::info(guard, out);
}
[[gnu::used]] Word kal_region_reserve(Word size, Word alignment, Word flags, Word, Word, Word, Word,
                                      Word, Word) {
    Guard guard;
    return memory::reserve(guard, size, alignment, as_size(flags));
}
[[gnu::used]] Word kal_region_commit(Word address, Word size, Word, Word, Word, Word, Word, Word,
                                     Word) {
    Guard guard;
    return memory::commit(guard, address, size);
}
[[gnu::used]] Word kal_region_decommit(Word address, Word size, Word, Word, Word, Word, Word, Word,
                                       Word) {
    Guard guard;
    return memory::decommit(guard, address, size);
}
[[gnu::used]] Word kal_region_discard(Word address, Word size, Word, Word, Word, Word, Word, Word,
                                      Word) {
    return memory::discard(address, size);
}
[[gnu::used]] Word kal_region_release(Word address, Word size, Word, Word, Word, Word, Word, Word,
                                      Word) {
    Guard guard;
    memory::release(guard, address, size);
    return 0;
}

// --- env ---

[[gnu::used]] Word kal_env_arg_count(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return static_cast<Word>(guard.process().arguments.size());
}
[[gnu::used]] Word kal_env_arg(Word index, Word out, Word room, Word, Word, Word, Word, Word,
                               Word) {
    Guard guard;
    const std::vector<std::string>& all = guard.process().arguments;
    return as_size(index) < all.size()
               ? guest::copy(all[static_cast<std::size_t>(index)], out, room)
               : -kNotFound;
}
[[gnu::used]] Word kal_env_var(Word name, Word length, Word out, Word room, Word, Word, Word, Word,
                               Word) {
    Guard guard;
    const std::optional<std::string> asked = guest::text(name, length, Size{1} << 16);
    if (!asked)
        return -kInvalid;
    for (const auto& [called, value] : guard.process().variables)
        if (called == *asked)
            return guest::copy(value, out, room);
    return -kNotFound;
}
[[gnu::used]] Word kal_env_var_count(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return static_cast<Word>(guard.process().variables.size());
}
[[gnu::used]] Word kal_env_var_at(Word index, Word out, Word room, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    const auto& all = guard.process().variables;
    return as_size(index) < all.size()
               ? guest::copy(all[static_cast<std::size_t>(index)].first, out, room)
               : -kNotFound;
}
[[gnu::used]] Word kal_env_image(Word out, Word room, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    const std::string& image = guard.process().image;
    return image.empty() ? -kNotFound : guest::copy(image, out, room);
}
[[gnu::used]] Word kal_env_loader(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return -kNotFound;
}
[[gnu::used]] Word kal_env_system(Word out, Word room, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return guest::copy(guard.process().system, out, room);
}
[[gnu::used]] Word kal_env_resources(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return programs::preference(guard.process());
}

// --- time and random ---

[[gnu::used]] Word kal_time_monotonic(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(host::monotonic());
}
[[gnu::used]] Word kal_time_wall(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(host::wall());
}
[[gnu::used]] Word kal_time_monotonic_granularity(Word, Word, Word, Word, Word, Word, Word, Word,
                                                  Word) {
    return static_cast<Word>(host::granularity());
}
[[gnu::used]] Word kal_time_sleep(Word nanoseconds, Word, Word, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    tasks::sleep(guard, as_size(nanoseconds));
    return 0;
}
[[gnu::used]] Word kal_random_fill(Word out, Word size, Word, Word, Word, Word, Word, Word, Word) {
    std::array<std::byte, 1024> some;
    for (Size done = 0; done < as_size(size);) {
        const Size now = std::min<Size>(some.size(), as_size(size) - done);
        host::random(some.data(), now);
        if (!host::write(as_size(out) + done, some.data(), now))
            return kInvalid;
        done += now;
    }
    return kOk;
}

// --- terminal ---

[[gnu::used]] Word kal_terminal_get_mode(Word stream, Word out, Word, Word, Word, Word, Word, Word,
                                         Word) {
    Guard guard;
    const Terminal* const terminal = terminal_of(guard, stream);
    if (!terminal)
        return kNotSupported;
    return guest::give(out, terminal->mode()) ? kOk : kInvalid;
}
[[gnu::used]] Word kal_terminal_set_mode(Word stream, Word mode, Word, Word, Word, Word, Word, Word,
                                         Word) {
    Guard guard;
    Terminal* const terminal = terminal_of(guard, stream);
    if (!terminal)
        return kNotSupported;
    terminal->set_mode(as_size(mode));
    return kOk;
}
[[gnu::used]] Word kal_terminal_size(Word stream, Word columns, Word rows, Word, Word, Word, Word,
                                     Word, Word) {
    Guard guard;
    const Terminal* const terminal = terminal_of(guard, stream);
    if (!terminal || !terminal->columns() || !terminal->rows())
        return kNotSupported;
    return guest::give(columns, Size{terminal->columns()}) &&
                   guest::give(rows, Size{terminal->rows()})
               ? kOk
               : kInvalid;
}
[[gnu::used]] Word kal_terminal_props(Word stream, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    const Terminal* const terminal = terminal_of(guard, stream);
    if (!terminal)
        return 0;
    return static_cast<Word>(term::has_mode | (terminal->columns() ? term::has_size : 0));
}

// --- timeout ---

[[gnu::used]] Word kal_timeout_read(Word stream, Word to, Word size, Word nanoseconds, Word, Word,
                                    Word, Word, Word) {
    return read(stream, to, size, limit_of(nanoseconds));
}
[[gnu::used]] Word kal_timeout_write(Word stream, Word from, Word size, Word nanoseconds, Word,
                                     Word, Word, Word, Word) {
    return write(stream, from, size, limit_of(nanoseconds));
}
[[gnu::used]] Word kal_timeout_granularity(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(host::granularity());
}
[[gnu::used]] Word kal_timeout_accept(Word listener, Word nanoseconds, Word out, Word, Word, Word,
                                      Word, Word, Word) {
    Guard guard;
    return connections::accept(guard, listener, out, deadline(limit_of(nanoseconds)));
}
[[gnu::used]] Word kal_timeout_conn_open(Word shape, Word place, Word nanoseconds, Word out, Word,
                                         Word, Word, Word, Word) {
    Guard guard;
    return connections::open(guard, as_size(shape), connections::place_of(place), out,
                             deadline(limit_of(nanoseconds)));
}
[[gnu::used]] Word kal_timeout_recv_from(Word datagram, Word to, Word size, Word from,
                                         Word nanoseconds, Word, Word, Word, Word) {
    Guard guard;
    return connections::receive_from(guard, datagram, to, size, from,
                                     deadline(limit_of(nanoseconds)));
}
[[gnu::used]] Word kal_timeout_wait_process(Word process, Word nanoseconds, Word status,
                                            Word terminated, Word, Word, Word, Word, Word) {
    Guard guard;
    return programs::wait(guard, process, status, terminated, deadline(limit_of(nanoseconds)));
}

// --- task ---

[[gnu::used]] Word kal_task_start(Word entry, Word argument, Word out, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    return tasks::start(guard, entry, argument, 0, out);
}
[[gnu::used]] Word kal_task_start_sized(Word entry, Word argument, Word stack, Word out, Word, Word,
                                        Word, Word, Word) {
    Guard guard;
    return tasks::start(guard, entry, argument, stack, out);
}
[[gnu::used]] Word kal_task_join(Word task, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return tasks::join(guard, task);
}
[[gnu::used]] Word kal_task_yield(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    // The page's workers have a scheduler of their own; a program that is over leaves here.
    Guard guard;
    return 0;
}
[[gnu::used]] Word kal_task_current(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(running()->identity);
}
[[gnu::used]] Word kal_task_stack(Word base, Word size, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return tasks::stack(guard, base, size);
}
[[gnu::used]] Word kal_task_parallelism(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return host::parallelism();
}
[[gnu::used]] Word kal_task_cores(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return host::cores();
}
[[gnu::used]] Word kal_task_set_priority(Word priority, Word, Word, Word, Word, Word, Word, Word,
                                         Word) {
    constexpr Size kBackground = 2;
    return as_size(priority) <= kBackground ? kNotSupported : kInvalid;
}
[[gnu::used]] Word kal_task_wait(Word address, Word expected, Word nanoseconds, Word, Word, Word,
                                 Word, Word, Word) {
    Guard guard;
    return tasks::wait(guard, address, expected, as_size(nanoseconds));
}
[[gnu::used]] Word kal_task_wake(Word address, Word count, Word woken, Word, Word, Word, Word, Word,
                                 Word) {
    Guard guard;
    return tasks::wake(guard, address, count, woken);
}

// --- process ---
#if defined(__wasm__)  // elsewhere the arguments past the eighth lie where only the convention says
[[gnu::used]] Word kal_process_spawn(Word how, Word path, Word path_length, Word arguments,
                                     Word argument_lengths, Word argument_count, Word variables,
                                     Word variable_lengths, Word stack) {
    // The last three lie on the stack.
    Word rest[3];
    if (!host::read(rest, as_size(stack), sizeof rest))
        return kInvalid;
    Guard guard;
    return programs::spawn(guard,
                           {how, path, path_length, arguments, argument_lengths, argument_count,
                            variables, variable_lengths, rest[0], rest[1], rest[2]});
}
#else
// In a program of this machine nothing can be started beside the one there is.
[[gnu::used]] int kal_process_spawn(const void*, const char*, Size, const char**, const Size*, Size,
                                    const char**, const Size*, Size, const void*, void*) {
    return kNotSupported;
}
#endif
[[gnu::used]] Word kal_process_pipe(Word reads, Word writes, Word, Word, Word, Word, Word, Word,
                                    Word) {
    Guard guard;
    return programs::pipe(guard, reads, writes);
}
[[gnu::used]] Word kal_process_wait(Word process, Word status, Word terminated, Word, Word, Word,
                                    Word, Word, Word) {
    Guard guard;
    return programs::wait(guard, process, status, terminated, kForever);
}
[[gnu::used]] Word kal_process_terminate(Word process, Word, Word, Word, Word, Word, Word, Word,
                                         Word) {
    Guard guard;
    return programs::terminate(guard, process);
}
[[gnu::used]] Word kal_process_stop_requested(Word, Word, Word, Word, Word, Word, Word, Word,
                                              Word) {
    Guard guard;
    return programs::stop_requested(guard);
}
[[gnu::used]] Word kal_process_end_as_requested(Word, Word, Word, Word, Word, Word, Word, Word,
                                                Word) {
    Guard guard;
    return programs::end_as_requested(guard);
}
[[gnu::used]] Word kal_process_self(Word out, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return programs::itself(guard, out);
}
[[gnu::used]] Word kal_process_open_id(Word id, Word out, Word, Word, Word, Word, Word, Word,
                                       Word) {
    Guard guard;
    return programs::open_id(guard, as_size(id), out);
}
[[gnu::used]] Word kal_process_info(Word process, Word wanted, Word out, Word, Word, Word, Word,
                                    Word, Word) {
    Guard guard;
    return programs::info(guard, process, static_cast<std::uint32_t>(wanted), out);
}
[[gnu::used]] Word kal_process_name(Word process, Word out, Word room, Word, Word, Word, Word, Word,
                                    Word) {
    Guard guard;
    return programs::name(guard, process, out, room);
}
[[gnu::used]] Word kal_process_limits(Word grants, Word, Word, Word, Word, Word, Word, Word, Word) {
    return programs::limits(grants);
}
[[gnu::used]] Word kal_process_job_enter(Word unit, Word, Word, Word, Word, Word, Word, Word,
                                         Word) {
    Guard guard;
    return programs::enter_unit(guard, unit);
}
[[gnu::used]] Word kal_process_job_terminate(Word unit, Word, Word, Word, Word, Word, Word, Word,
                                             Word) {
    Guard guard;
    return programs::terminate_unit(guard, unit);
}
[[gnu::used]] Word kal_process_job_foreground(Word terminal, Word unit, Word, Word, Word, Word,
                                              Word, Word, Word) {
    Guard guard;
    return programs::foreground(guard, terminal, unit);
}
[[gnu::used]] Word kal_process_job_create(Word out, Word reference, Word room, Word used, Word,
                                          Word, Word, Word, Word) {
    Guard guard;
    return programs::create_unit(guard, out, reference, room, used);
}
[[gnu::used]] Word kal_process_job_open(Word reference, Word length, Word out, Word, Word, Word,
                                        Word, Word, Word) {
    Guard guard;
    return programs::open_unit(guard, reference, length, out);
}
[[gnu::used]] Word kal_process_job_observe(Word unit, Word reference, Word length, Word state, Word,
                                           Word, Word, Word, Word) {
    Guard guard;
    return programs::observe_unit(guard, unit, reference, length, state);
}
[[gnu::used]] Word kal_process_job_retire(Word unit, Word reference, Word length, Word continuation,
                                          Word state, Word, Word, Word, Word) {
    Guard guard;
    return programs::retire_unit(guard, unit, reference, length, continuation, state);
}
[[gnu::used]] Word kal_process_job_usage(Word unit, Word out, Word, Word, Word, Word, Word, Word,
                                         Word) {
    Guard guard;
    return programs::use_of_unit(guard, unit, out);
}
[[gnu::used]] Word kal_process_job_limit(Word unit, Word sort, Word value, Word, Word, Word, Word,
                                         Word, Word) {
    Guard guard;
    return programs::limit_unit(guard, unit, as_size(sort), as_size(value));
}
[[gnu::used]] Word kal_process_job_members(Word unit, Word ids, Word room, Word count, Word, Word,
                                           Word, Word, Word) {
    Guard guard;
    return programs::members_of_unit(guard, unit, ids, room, count);
}
[[gnu::used]] Word kal_process_job_reference(Word unit, Word reference, Word room, Word used, Word,
                                             Word, Word, Word, Word) {
    Guard guard;
    return programs::reference_of_unit(guard, unit, reference, room, used);
}
[[gnu::used]] Word kal_process_job_pause(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}
[[gnu::used]] Word kal_process_job_resume(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}

// --- space ---

[[gnu::used]] Word kal_space_start(Word entry, Word argument, Word stack, Word out, Word, Word,
                                   Word, Word, Word) {
    Guard guard;
    return programs::start_copy(guard, entry, argument, stack, out);
}

// --- secrets ---

[[gnu::used]] Word kal_secret_open(Word out, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return secrets::open(guard, out);
}
[[gnu::used]] Word kal_secret_put(Word store, Word service, Word service_length, Word account,
                                  Word account_length, Word secret, Word length, Word, Word) {
    Guard guard;
    return secrets::put(guard, store, {service, service_length, account, account_length}, secret,
                        length);
}
[[gnu::used]] Word kal_secret_get(Word store, Word service, Word service_length, Word account,
                                  Word account_length, Word out, Word room, Word, Word) {
    Guard guard;
    return secrets::get(guard, store, {service, service_length, account, account_length}, out,
                        room);
}
[[gnu::used]] Word kal_secret_remove(Word store, Word service, Word service_length, Word account,
                                     Word account_length, Word, Word, Word, Word) {
    Guard guard;
    return secrets::remove(guard, store, {service, service_length, account, account_length});
}

// --- conn ---
[[gnu::used]] Word kal_conn_pair(Word shape, Word first, Word second, Word, Word, Word, Word, Word,
                                 Word) {
    Guard guard;
    return connections::pair(guard, as_size(shape), first, second);
}
[[gnu::used]] Word kal_conn_listen(Word shape, Word place, Word out, Word, Word, Word, Word, Word,
                                   Word) {
    Guard guard;
    return connections::listen(guard, as_size(shape), connections::place_of(place), out);
}
[[gnu::used]] Word kal_conn_accept(Word listener, Word out, Word, Word, Word, Word, Word, Word,
                                   Word) {
    Guard guard;
    return connections::accept(guard, listener, out, kForever);
}
[[gnu::used]] Word kal_conn_open(Word shape, Word place, Word out, Word, Word, Word, Word, Word,
                                 Word) {
    Guard guard;
    return connections::open(guard, as_size(shape), connections::place_of(place), out, kForever);
}
[[gnu::used]] Word kal_conn_adopt(Word stream, Word shape, Word out, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    return connections::adopt(guard, stream, as_size(shape), out);
}
[[gnu::used]] Word kal_conn_send(Word connection, Word message, Word sent, Word, Word, Word, Word,
                                 Word, Word) {
    Guard guard;
    return connections::send(guard, connection, message, sent);
}
[[gnu::used]] Word kal_conn_recv(Word connection, Word message, Word, Word, Word, Word, Word, Word,
                                 Word) {
    Guard guard;
    return connections::receive(guard, connection, message);
}
[[gnu::used]] Word kal_conn_shutdown(Word connection, Word which, Word, Word, Word, Word, Word,
                                     Word, Word) {
    Guard guard;
    return connections::shutdown(guard, connection, static_cast<int>(which));
}
[[gnu::used]] Word kal_conn_endpoint(Word kind, Word handle, Word which, Word out, Word, Word, Word,
                                     Word, Word) {
    Guard guard;
    return connections::endpoint(guard, as_size(kind), handle, static_cast<int>(which), out);
}
[[gnu::used]] Word kal_conn_limits(Word shape, Word bytes, Word handles, Word, Word, Word, Word,
                                   Word, Word) {
    return connections::limits(as_size(shape), bytes, handles);
}

// --- datagram ---
[[gnu::used]] Word kal_datagram_open(Word local, Word out, Word, Word, Word, Word, Word, Word,
                                     Word) {
    Guard guard;
    return connections::open_datagram(guard, local, out);
}
[[gnu::used]] Word kal_datagram_local(Word datagram, Word out, Word, Word, Word, Word, Word, Word,
                                      Word) {
    Guard guard;
    return connections::datagram_local(guard, datagram, out);
}
[[gnu::used]] Word kal_datagram_send_to(Word datagram, Word from, Word size, Word to, Word, Word,
                                        Word, Word, Word) {
    Guard guard;
    return connections::send_to(guard, datagram, from, size, to);
}
[[gnu::used]] Word kal_datagram_recv_from(Word datagram, Word to, Word size, Word from, Word, Word,
                                          Word, Word, Word) {
    Guard guard;
    return connections::receive_from(guard, datagram, to, size, from, kForever);
}

// --- event ---
[[gnu::used]] Word kal_event_open(Word out, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return events::open(guard, out);
}
[[gnu::used]] Word kal_event_read(Word queue, Word stream, Word to, Word size, Word tag, Word, Word,
                                  Word, Word) {
    Guard guard;
    return events::read(guard, queue, stream_of(guard, stream), stream, to, size, tag);
}
[[gnu::used]] Word kal_event_write(Word queue, Word stream, Word from, Word size, Word tag, Word,
                                   Word, Word, Word) {
    Guard guard;
    return events::write(guard, queue, stream_of(guard, stream), stream, from, size, tag);
}
[[gnu::used]] Word kal_event_recv(Word queue, Word connection, Word message, Word tag, Word, Word,
                                  Word, Word, Word) {
    Guard guard;
    return events::receive(guard, queue, connection, message, tag);
}
[[gnu::used]] Word kal_event_send(Word queue, Word connection, Word message, Word tag, Word, Word,
                                  Word, Word, Word) {
    Guard guard;
    return events::send(guard, queue, connection, message, tag);
}
[[gnu::used]] Word kal_event_accept(Word queue, Word listener, Word tag, Word, Word, Word, Word,
                                    Word, Word) {
    Guard guard;
    return events::accept(guard, queue, listener, tag);
}
[[gnu::used]] Word kal_event_exit(Word queue, Word process, Word tag, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    return events::exit(guard, queue, process, tag);
}
[[gnu::used]] Word kal_event_watch(Word queue, Word directory, Word tag, Word, Word, Word, Word,
                                   Word, Word) {
    Guard guard;
    return events::watch(guard, queue, directory, tag);
}
[[gnu::used]] Word kal_event_post(Word queue, Word tag, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return events::post(guard, queue, tag);
}
[[gnu::used]] Word kal_event_cancel(Word queue, Word tag, Word, Word, Word, Word, Word, Word,
                                    Word) {
    Guard guard;
    return events::cancel(guard, queue, tag);
}
[[gnu::used]] Word kal_event_wait(Word queue, Word out, Word count, Word nanoseconds, Word, Word,
                                  Word, Word, Word) {
    Guard guard;
    return events::wait(guard, queue, out, count, as_size(nanoseconds));
}

// --- fs ---

[[gnu::used]] Word kal_fs_preopen_count(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return files::preopen_count(guard);
}
[[gnu::used]] Word kal_fs_preopen(Word index, Word out, Word name, Word room, Word length, Word,
                                  Word, Word, Word) {
    Guard guard;
    return files::preopen(guard, index, out, name, room, length);
}
[[gnu::used]] Word kal_fs_props(Word directory, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return files::properties(guard, directory);
}
[[gnu::used]] Word kal_fs_max_name(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return static_cast<Word>(Volume::kNameLimit);
}
[[gnu::used]] Word kal_fs_open_dir(Word base, Word name, Word length, Word out, Word, Word, Word,
                                   Word, Word) {
    Guard guard;
    return files::open_directory(guard, {base, name, length}, out);
}
[[gnu::used]] Word kal_fs_open(Word base, Word name, Word length, Word flags, Word out, Word, Word,
                               Word, Word) {
    Guard guard;
    return files::open(guard, {base, name, length}, as_size(flags), out);
}
[[gnu::used]] Word kal_fs_seek(Word file, Word offset, Word whence, Word result, Word, Word, Word,
                               Word, Word) {
    Guard guard;
    return files::seek(guard, file, offset, static_cast<int>(whence), result);
}
[[gnu::used]] Word kal_fs_truncate(Word file, Word size, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return files::truncate(guard, file, as_size(size));
}
[[gnu::used]] Word kal_fs_read_at(Word file, Word to, Word size, Word offset, Word, Word, Word,
                                  Word, Word) {
    Guard guard;
    return files::read_at(guard, file, to, size, as_size(offset));
}
[[gnu::used]] Word kal_fs_write_at(Word file, Word from, Word size, Word offset, Word, Word, Word,
                                   Word, Word) {
    Guard guard;
    return files::write_at(guard, file, from, size, as_size(offset));
}
[[gnu::used]] Word kal_fs_info(Word base, Word name, Word length, Word flags, Word wanted, Word out,
                               Word, Word, Word) {
    Guard guard;
    return files::info(guard, {base, name, length}, as_size(flags),
                       static_cast<std::uint32_t>(wanted), out);
}
[[gnu::used]] Word kal_fs_file_info(Word file, Word wanted, Word out, Word, Word, Word, Word, Word,
                                    Word) {
    Guard guard;
    return files::file_info(guard, file, static_cast<std::uint32_t>(wanted), out);
}
[[gnu::used]] Word kal_fs_set_modified(Word file, Word when, Word, Word, Word, Word, Word, Word,
                                       Word) {
    Guard guard;
    return files::set_modified(guard, file, as_size(when));
}
[[gnu::used]] Word kal_fs_set_modified_at(Word base, Word name, Word length, Word when, Word, Word,
                                          Word, Word, Word) {
    Guard guard;
    return files::set_modified_at(guard, {base, name, length}, as_size(when));
}
[[gnu::used]] Word kal_fs_set_executable_at(Word base, Word name, Word length, Word executable,
                                            Word, Word, Word, Word, Word) {
    Guard guard;
    return files::set_executable_at(guard, {base, name, length},
                                    static_cast<std::int32_t>(executable) != 0);
}
[[gnu::used]] Word kal_fs_set_writable_at(Word base, Word name, Word length, Word writable, Word,
                                          Word, Word, Word, Word) {
    Guard guard;
    return files::set_writable_at(guard, {base, name, length},
                                  static_cast<std::int32_t>(writable) != 0);
}
[[gnu::used]] Word kal_fs_mkdir(Word base, Word name, Word length, Word, Word, Word, Word, Word,
                                Word) {
    Guard guard;
    return files::make_directory(guard, {base, name, length});
}
[[gnu::used]] Word kal_fs_remove(Word base, Word name, Word length, Word, Word, Word, Word, Word,
                                 Word) {
    Guard guard;
    return files::remove(guard, {base, name, length});
}
[[gnu::used]] Word kal_fs_rename(Word from, Word from_name, Word from_length, Word to, Word to_name,
                                 Word to_length, Word, Word, Word) {
    Guard guard;
    return files::rename(guard, {from, from_name, from_length}, {to, to_name, to_length}, 0);
}
[[gnu::used]] Word kal_fs_rename_flags(Word from, Word from_name, Word from_length, Word to,
                                       Word to_name, Word to_length, Word flags, Word, Word) {
    Guard guard;
    return files::rename(guard, {from, from_name, from_length}, {to, to_name, to_length},
                         as_size(flags));
}
[[gnu::used]] Word kal_fs_link_create(Word base, Word name, Word length, Word target,
                                      Word target_length, Word flags, Word, Word, Word) {
    Guard guard;
    return files::link(guard, {base, name, length}, target, target_length, as_size(flags));
}
[[gnu::used]] Word kal_fs_link_read(Word base, Word name, Word length, Word out, Word room, Word,
                                    Word, Word, Word) {
    Guard guard;
    return files::read_link(guard, {base, name, length}, out, room);
}
[[gnu::used]] Word kal_fs_hard_link(Word from, Word from_name, Word from_length, Word to,
                                    Word to_name, Word to_length, Word, Word, Word) {
    Guard guard;
    return files::hard_link(guard, {from, from_name, from_length}, {to, to_name, to_length});
}
[[gnu::used]] Word kal_fs_resolved_name(Word base, Word name, Word length, Word out, Word room,
                                        Word, Word, Word, Word) {
    Guard guard;
    return files::resolved_name(guard, {base, name, length}, out, room);
}
[[gnu::used]] Word kal_fs_lock(Word file, Word start, Word size, Word mode, Word, Word, Word, Word,
                               Word) {
    Guard guard;
    return files::lock(guard, file, as_size(start), as_size(size), as_size(mode));
}
[[gnu::used]] Word kal_fs_unlock(Word file, Word start, Word size, Word, Word, Word, Word, Word,
                                 Word) {
    Guard guard;
    return files::unlock(guard, file, as_size(start), as_size(size));
}
[[gnu::used]] Word kal_fs_capacity(Word directory, Word total, Word available, Word, Word, Word,
                                   Word, Word, Word) {
    Guard guard;
    return files::capacity(guard, directory, total, available);
}
[[gnu::used]] Word kal_fs_flush_dir(Word directory, Word, Word, Word, Word, Word, Word, Word,
                                    Word) {
    Guard guard;
    return files::flush_directory(guard, directory);
}
[[gnu::used]] Word kal_fs_list_begin(Word directory, Word iterator, Word, Word, Word, Word, Word,
                                     Word, Word) {
    Guard guard;
    return files::list_begin(guard, directory, iterator);
}
[[gnu::used]] Word kal_fs_list_next(Word directory, Word iterator, Word name, Word room,
                                    Word length, Word kind, Word, Word, Word) {
    Guard guard;
    return files::list_next(guard, directory, iterator, name, room, length, kind);
}
[[gnu::used]] Word kal_fs_list_next_info(Word directory, Word iterator, Word name, Word room,
                                         Word length, Word wanted, Word info, Word, Word) {
    Guard guard;
    return files::list_next_info(guard, directory, iterator, name, room, length,
                                 static_cast<std::uint32_t>(wanted), info);
}
[[gnu::used]] Word kal_fs_dir_attenuate(Word directory, Word rights, Word out, Word, Word, Word,
                                        Word, Word, Word) {
    Guard guard;
    return files::attenuate(guard, directory, rights, out);
}
[[gnu::used]] Word kal_fs_dir_apart(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}
[[gnu::used]] Word kal_fs_apart_begin(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}
[[gnu::used]] Word kal_fs_apart_next(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}

// --- map ---

[[gnu::used]] Word kal_map_file(Word file, Word offset, Word length, Word how, Word out, Word, Word,
                                Word, Word) {
    Guard guard;
    return files::map(guard, file, as_size(offset), as_size(length), as_size(how), out);
}
[[gnu::used]] Word kal_map_sync(Word region, Word length, Word, Word, Word, Word, Word, Word,
                                Word) {
    Guard guard;
    return files::map_sync(guard, region, as_size(length));
}
[[gnu::used]] Word kal_map_release(Word region, Word length, Word, Word, Word, Word, Word, Word,
                                   Word) {
    Guard guard;
    files::map_release(guard, region, as_size(length));
    return 0;
}

// --- prof: nothing measures a program here ---

[[gnu::used]] Word kal_prof_active(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}
[[gnu::used]] Word kal_prof_counter(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kOk;
}
[[gnu::used]] Word kal_prof_mark(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}
[[gnu::used]] Word kal_prof_sample_begin(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}
[[gnu::used]] Word kal_prof_sample_take(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}
[[gnu::used]] Word kal_prof_sample_end(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}
[[gnu::used]] Word kal_prof_touch_begin(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}
[[gnu::used]] Word kal_prof_touch_take(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}
[[gnu::used]] Word kal_prof_touch_end(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return kNotSupported;
}

// --- the names of earlier versions, which images built with them ask for ---

[[gnu::used]] Word kal_time_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(interface::time);
}
[[gnu::used]] Word kal_random_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}
[[gnu::used]] Word kal_task_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(interface::task);
}
[[gnu::used]] Word kal_region_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(interface::region);
}
[[gnu::used]] Word kal_fs_close_dir(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    close(Handle::directory, number);
    return 0;
}
[[gnu::used]] Word kal_fs_close_file(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    close(Handle::file, number);
    return 0;
}
[[gnu::used]] Word kal_fs_stream(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return stream_of(guard, number) ? number : 0;
}

[[gnu::used]] Word kal_process_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(interface::process);
}
[[gnu::used]] Word kal_process_channel(Word reads, Word writes, Word, Word, Word, Word, Word, Word,
                                       Word) {
    Guard guard;
    return programs::pipe(guard, reads, writes);
}
[[gnu::used]] Word kal_process_channel_close(Word number, Word, Word, Word, Word, Word, Word, Word,
                                             Word) {
    close(Handle::owned_stream, number);
    return 0;
}
[[gnu::used]] Word kal_process_close(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    close(Handle::process, number);
    return 0;
}
[[gnu::used]] Word kal_process_job_close(Word number, Word, Word, Word, Word, Word, Word, Word,
                                         Word) {
    close(Handle::job, number);
    return 0;
}

[[gnu::used]] Word kal_net_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(interface::connection);
}
[[gnu::used]] Word kal_net_connect(Word address, Word out, Word, Word, Word, Word, Word, Word,
                                   Word) {
    Guard guard;
    return connections::open(guard, 0, connections::address_of(address), out, kForever);
}
[[gnu::used]] Word kal_net_connect_at(Word base, Word name, Word length, Word out, Word, Word, Word,
                                      Word, Word) {
    Guard guard;
    return connections::open(guard, 0, connections::name_of({base, name, length}), out, kForever);
}
[[gnu::used]] Word kal_net_listen(Word address, Word out, Word, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    return connections::listen(guard, 0, connections::address_of(address), out);
}
[[gnu::used]] Word kal_net_listen_at(Word base, Word name, Word length, Word out, Word, Word, Word,
                                     Word, Word) {
    Guard guard;
    return connections::listen(guard, 0, connections::name_of({base, name, length}), out);
}
[[gnu::used]] Word kal_net_accept(Word listener, Word out, Word, Word, Word, Word, Word, Word,
                                  Word) {
    Guard guard;
    return connections::accept(guard, listener, out, kForever);
}
[[gnu::used]] Word kal_net_shutdown(Word connection, Word which, Word, Word, Word, Word, Word, Word,
                                    Word) {
    Guard guard;
    return connections::shutdown(guard, connection, static_cast<int>(which));
}
[[gnu::used]] Word kal_net_peer(Word handle, Word out, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return connections::endpoint(guard, static_cast<Size>(Handle::connection), handle, 0, out);
}
[[gnu::used]] Word kal_net_local(Word handle, Word out, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return connections::endpoint(guard, static_cast<Size>(Handle::connection), handle, 1, out);
}
[[gnu::used]] Word kal_net_listener_local(Word handle, Word out, Word, Word, Word, Word, Word, Word,
                                          Word) {
    Guard guard;
    return connections::endpoint(guard, static_cast<Size>(Handle::listener), handle, 1, out);
}
[[gnu::used]] Word kal_net_stream(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return stream_of(guard, number) ? number : 0;
}
[[gnu::used]] Word kal_net_close(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    close(Handle::connection, number);
    return 0;
}
[[gnu::used]] Word kal_net_close_listener(Word number, Word, Word, Word, Word, Word, Word, Word,
                                          Word) {
    close(Handle::listener, number);
    return 0;
}
[[gnu::used]] Word kal_datagram_close(Word number, Word, Word, Word, Word, Word, Word, Word, Word) {
    close(Handle::datagram, number);
    return 0;
}
[[gnu::used]] Word kal_datagram_props(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return properties(interface::datagram);
}

// --- the loader's names (oki.h), for a program that is one image ---

[[gnu::used]] Word oki_at_end(Word ends, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    loader::at_end(guard, ends);
    return 0;
}
[[gnu::used]] Word oki_exit(Word status, Word, Word, Word, Word, Word, Word, Word, Word stack) {
    loader::exit(static_cast<int>(status), as_size(stack));
}
[[gnu::used]] Word oki_each(Word callback, Word context, Word, Word, Word, Word, Word, Word,
                            Word stack) {
    return loader::each(callback, context, as_size(stack));
}
[[gnu::used]] Word oki_containing(Word address, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    const Process& process = guard.process();
    const Size at = as_size(address);
    return at >= process.base && at < process.end ? static_cast<Word>(process.base) : 0;
}
[[gnu::used]] Word oki_base(Word image, Word, Word, Word, Word, Word, Word, Word, Word) {
    Guard guard;
    return image ? image : static_cast<Word>(guard.process().base);
}
[[gnu::used]] Word oki_hold(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}
[[gnu::used]] Word oki_close(Word, Word, Word, Word, Word, Word, Word, Word, Word) {
    return 0;
}

}  // extern "C"
