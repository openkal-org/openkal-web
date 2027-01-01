module openkal.web;
import std;
import :connections;
import :events;
import :files;
import :guest;
import :object;
import :process;
import :programs;
import :stream;
import :types;
import :volume;

namespace okweb {

Events::~Events() {
    for (const Operation& operation : operations_)
        forget(operation);
}

void Events::stirred() {
    stirred_ = true;
    stirring_.wake_all();
}

namespace {

// What wakes an operation that could not be carried out, or null where it always can be.
Queue* source_of(const Events::Operation& operation) {
    Object& object = *operation.object;
    switch (operation.sort) {
        case Events::Sort::read:
            return static_cast<Stream&>(object).readable();
        case Events::Sort::write:
            return static_cast<Stream&>(object).writable();
        case Events::Sort::receive:
            return static_cast<Connection&>(object).readable();
        case Events::Sort::send:
            return static_cast<Connection&>(object).writable();
        case Events::Sort::accept:
            return &static_cast<Listener&>(object).arrived;
        case Events::Sort::exit:
            return &static_cast<Held&>(object).process->over_queue;
        case Events::Sort::watch:
            return &static_cast<OpenDirectory&>(object).directory().changes;
    }
    return nullptr;
}

// Two operations of these sorts on one object would each take a part of what the other is to have.
bool excludes(Events::Sort one, Events::Sort other) {
    const auto direction = [](Events::Sort sort) {
        return sort == Events::Sort::receive ? Events::Sort::read
               : sort == Events::Sort::send  ? Events::Sort::write
                                             : sort;
    };
    return direction(one) == direction(other);
}

}  // namespace

void Events::forget(const Operation& operation) {
    // Another operation of this queue may be upon the same source.
    Queue* const source = operation.source.value_or(nullptr);
    if (!source)
        return;
    const bool shared = std::ranges::any_of(operations_, [&](const Operation& other) {
        return &other != &operation && other.source == operation.source;
    });
    if (!shared)
        source->leave(*this);
}

int Events::submit(Operation operation) {
    for (const Operation& other : operations_)
        if (other.object == operation.object && excludes(other.sort, operation.sort))
            return kAgain;
    operation.source = source_of(operation);
    if (*operation.source)
        (*operation.source)->watch(*this);
    operations_.push_back(std::move(operation));
    stirred();
    return kOk;
}

void Events::complete(const Operation& operation, Word result, Size word, Size count) {
    completions_.push_back({sizeof(Completion), operation.tag, result, word, count});
}

void Events::post(Size tag) {
    completions_.push_back({sizeof(Completion), tag, 0, 0, 0});
    stirred();
}

// It is over, and what is behind it.
Events::Place Events::end(Place operation) {
    forget(*operation);
    return operations_.erase(operation);
}

// Completes it as cancelled, once it is not being carried out; what is behind it.
Events::Place Events::cancel(Place operation) {
    if (operation->is_carried) {
        operation->is_cancelled = true;
        return std::next(operation);
    }
    complete(*operation, -kClosed);
    stirred();
    return end(operation);
}

int Events::cancel(Size tag) {
    const auto found = std::ranges::find_if(operations_, [&](const Operation& operation) {
        return operation.tag == tag && !operation.is_cancelled;
    });
    if (found == operations_.end())
        return kNotFound;
    cancel(found);
    return kOk;
}

void Events::released(Word number) {
    for (Place operation = operations_.begin(); operation != operations_.end();)
        operation = operation->number == number ? cancel(operation) : std::next(operation);
}

// True where it completed: a source that has nothing yet leaves it as it is.
bool Events::carry_out(Guard& guard, Operation& operation) {
    Object& object = *operation.object;
    switch (operation.sort) {
        case Sort::read:
            {
                const Word moved =
                    static_cast<Stream&>(object).read(guard, as_size(operation.buffer),
                                                      operation.size, kNow);
                if (moved == -kAgain)
                    return false;
                complete(operation, moved);
                return true;
            }
        case Sort::write:
            {
                const Word moved =
                    static_cast<Stream&>(object).write(guard,
                                                       as_size(operation.buffer) + operation.done,
                                                       operation.size - operation.done, kNow);
                if (moved == -kAgain)
                    return false;
                if (moved < 0) {
                    complete(operation, moved);
                    return true;
                }
                operation.done += as_size(moved);
                if (operation.done < operation.size)
                    return false;
                complete(operation, static_cast<Word>(operation.size));
                return true;
            }
        case Sort::receive:
            {
                Size count = 0;
                const Word moved =
                    static_cast<Connection&>(object).receive(guard, operation.buffer, kNow, count);
                if (moved == -kAgain)
                    return false;
                complete(operation, moved, 0, count);
                return true;
            }
        case Sort::send:
            {
                const Word moved =
                    static_cast<Connection&>(object).send(guard, operation.buffer, kNow);
                if (moved == -kAgain)
                    return false;
                complete(operation, moved);
                return true;
            }
        case Sort::accept:
            {
                Ref<Connection> connection = connections::next(static_cast<Listener&>(object));
                if (!connection)
                    return false;
                const Word handle =
                    guard.process().handles.add(Handle::connection, std::move(connection));
                complete(operation, 0, as_size(handle));
                return true;
            }
        case Sort::exit:
            {
                const Process& process = *static_cast<Held&>(object).process;
                if (!process.over)
                    return false;
                complete(operation, 0, static_cast<Size>(static_cast<std::int64_t>(process.status)),
                         static_cast<Size>(process.terminated));
                return true;
            }
        case Sort::watch:
            if (static_cast<OpenDirectory&>(object).directory().changes_seen == operation.seen)
                return false;
            complete(operation, 0);
            return true;
    }
    return false;
}

Word Events::wait(Guard& guard, Word out, Size count, Size until) {
    if (waited_)
        return -kAgain;
    if (!count)
        return -kInvalid;
    waited_ = true;
    for (;;) {
        if (std::exchange(stirred_, false))
            for (Place operation = operations_.begin(); operation != operations_.end();) {
                operation->is_carried = true;
                const bool is_done = carry_out(guard, *operation);
                operation->is_carried = false;
                operation = is_done                   ? end(operation)
                            : operation->is_cancelled ? cancel(operation)
                                                      : std::next(operation);
            }
        if (!completions_.empty())
            break;
        if (stirred_)
            continue;
        const Waited waited = stirring_.wait(guard, until);
        if (waited == Waited::woken)
            continue;
        waited_ = false;
        return 0;
    }
    waited_ = false;
    Size written = 0;
    while (written < count && !completions_.empty()) {
        if (!guest::give(out + static_cast<Word>(written * sizeof(Completion)),
                         completions_.front()))
            return written ? static_cast<Word>(written) : -kInvalid;
        completions_.pop_front();
        ++written;
    }
    return static_cast<Word>(written);
}

// --- the operations ------------------------------------------------------------------------------

namespace events {

namespace {

Events* events_of(Guard& guard, Word queue) {
    return guard.process().handles.find<Events>(Handle::event, queue);
}

int submit(Guard& guard, Word queue, Events::Operation operation) {
    Events* const events = events_of(guard, queue);
    if (!events || !operation.object)
        return kInvalid;
    return events->submit(std::move(operation));
}

}  // namespace

int open(Guard& guard, Word out) {
    const Word handle = guard.process().handles.add(Handle::event, made<Events>());
    return guest::give(out, handle) ? kOk : kInvalid;
}

int read(Guard& guard, Word queue, Ref<Stream> stream, Word number, Word to, Word size, Word tag) {
    return submit(guard, queue,
                  {.sort = Events::Sort::read,
                   .tag = as_size(tag),
                   .object = stream,
                   .number = number,
                   .buffer = to,
                   .size = as_size(size)});
}

int write(Guard& guard, Word queue, Ref<Stream> stream, Word number, Word from, Word size,
          Word tag) {
    return submit(guard, queue,
                  {.sort = Events::Sort::write,
                   .tag = as_size(tag),
                   .object = stream,
                   .number = number,
                   .buffer = from,
                   .size = as_size(size)});
}

int receive(Guard& guard, Word queue, Word connection, Word message, Word tag) {
    return submit(guard, queue,
                  {.sort = Events::Sort::receive,
                   .tag = as_size(tag),
                   .object = Ref(guard.process().handles.find(Handle::connection, connection)),
                   .number = connection,
                   .buffer = message});
}

int send(Guard& guard, Word queue, Word connection, Word message, Word tag) {
    return submit(guard, queue,
                  {.sort = Events::Sort::send,
                   .tag = as_size(tag),
                   .object = Ref(guard.process().handles.find(Handle::connection, connection)),
                   .number = connection,
                   .buffer = message});
}

int accept(Guard& guard, Word queue, Word listener, Word tag) {
    return submit(guard, queue,
                  {.sort = Events::Sort::accept,
                   .tag = as_size(tag),
                   .object = Ref(guard.process().handles.find(Handle::listener, listener)),
                   .number = listener});
}

int exit(Guard& guard, Word queue, Word process, Word tag) {
    Held* const held = guard.process().handles.find<Held>(Handle::process, process);
    if (held && held->how != Held::How::started)
        return held->how == Held::How::itself ? kInvalid : kNotSupported;
    return submit(guard, queue,
                  {.sort = Events::Sort::exit,
                   .tag = as_size(tag),
                   .object = Ref<Object>(held),
                   .number = process});
}

int watch(Guard& guard, Word queue, Word directory, Word tag) {
    OpenDirectory* const opened =
        guard.process().handles.find<OpenDirectory>(Handle::directory, directory);
    if (!opened)
        return kInvalid;
    return submit(guard, queue,
                  {.sort = Events::Sort::watch,
                   .tag = as_size(tag),
                   .object = Ref<Object>(opened),
                   .number = directory,
                   .seen = opened->directory().changes_seen});
}

int post(Guard& guard, Word queue, Word tag) {
    Events* const events = events_of(guard, queue);
    if (!events)
        return kInvalid;
    events->post(as_size(tag));
    return kOk;
}

int cancel(Guard& guard, Word queue, Word tag) {
    Events* const events = events_of(guard, queue);
    return events ? events->cancel(as_size(tag)) : kInvalid;
}

Word wait(Guard& guard, Word queue, Word out, Word count, Size nanoseconds) {
    const Ref<Events> events(events_of(guard, queue));
    if (!events)
        return -kInvalid;
    return events->wait(guard, out, as_size(count), nanoseconds ? deadline(nanoseconds) : kNow);
}

}  // namespace events

}  // namespace okweb
