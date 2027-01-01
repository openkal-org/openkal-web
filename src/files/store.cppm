// The volume outlasting the page: one file, in which a log says what there is and the parts of
// files lie beside it (docs/spec/volume.md).
//
// What is in memory runs ahead. Every so often, and whenever a program asks for it, the changes
// since the last time are written as one: the file then has the volume as it was at one moment, and
// has it whole wherever the writing is cut off, because nothing is written over that is still
// needed. One worker does all reading and writing (`run'); it holds the lock only to see what there
// is to do and to say that it was done.
export module openkal.web:store;
import std;
import :host;
import :object;
import :process;
import :space;
import :types;
import :volume;

export namespace okweb {

// Who has the lock and can let it go to wait: a task in its program, or the page's worker.
struct Holding {
    Holding(Guard& of) : guard(&of) {}
    Holding(Outside& of) : page(&of) {}
    Guard* guard = nullptr;
    Outside* page = nullptr;
};

class Store {
public:
    static constexpr Size kUnit = 4096;

    // Reads what the medium has into the volume, which has nothing yet; or begins a new one where
    // the medium is empty. `kInvalid' where it has something else, `kNotSupported' where it is of a
    // later form. At most so many bytes are kept. `runs' says that a worker is going to `run'.
    int open(host::Medium& medium, Size most, bool runs);
    void close();
    // A log no longer than this is not begun anew.
    void least_log(Size size) {
        least_log_ = size;
    }
    bool is_there() const {
        return medium_ != nullptr;
    }

    // Reads and writes until `finish' was asked for, and everything up to then is written.
    void run();
    void finish();
    bool is_running() const {
        return std::atomic_ref(is_running_).load();
    }
    // Writes what changed, at once. For `run', and for tests.
    int commit();

    // --- what the volume tells it, with the lock held
    // ---------------------------------------------
    void touch(Node& node);
    void name(Directory& directory, std::string_view called);
    // Of so many bytes the store had at a place for a file, those behind the first `size' are its
    // no longer.
    void release(const Node& of, std::uint32_t place, Size had, Size size = 0);
    // Reads while the caller holds the lock, for those that cannot let it go.
    bool load(std::uint32_t place, std::span<std::byte> to);

    // --- waiting for it
    // --------------------------------------------------------------------------- The parts of a
    // range that are to be read are in memory after this, or those of which a write leaves
    // something; what could not be had is read when it is used, with the lock held. `waited' is set
    // where the lock was let go in between: what was known before may be otherwise.
    int fetch(Holding held, File& file, Size offset, Size size, bool writes, bool& waited);
    // Memory for so many bytes that are to be written.
    int make_room(Holding held, Size size, bool& waited);
    // Everything that was done before is written.
    int settle(Holding held);
    // Asks for the same without waiting; `settled' says how far it is.
    Size ask();
    Size settled() const {
        return settled_;
    }
    int refusal() const {
        return refused_;
    }

    Size most() const {
        return most_;
    }
    Size taken() const {
        return space_.taken();
    }
private:
    struct Range {
        Size at = 0;
        Size size = 0;
    };
    struct Wanted {
        Ref<File> file;
        Size index;
    };
    struct Saved {
        Ref<File> file;
        Ref<Block> block;
        Size index;
        Size at;
        Size size;
    };
    struct Urgent {
        std::uint32_t place = 0;
        std::span<std::byte> to;
        bool done = false;
    };

    // Until something was read or written; false where the program is over.
    bool wait(Holding held);
    void stir();
    void tell_all();
    void serve();
    void serve_urgent();
    int place_parts(std::span<const Ref<Node>> nodes, std::vector<Saved>& saved);
    void undo(std::vector<Saved>& saved);
    int grow();
    int settled_with(int error, Size answers);
    std::vector<Ref<Node>> all_nodes() const;
    int read_log(host::Medium& medium);
    bool apply(std::string_view records, std::map<Size, Ref<Node>>& nodes);

    host::Medium* medium_ = nullptr;
    Size most_ = 0;
    Size size_ = 0;  // of the medium
    Space space_;    // of the medium, given to parts and to the log

    // The log: where it goes on, and what is in it since it was begun anew.
    std::vector<Range> segments_;
    Size least_log_ = Size{4} << 20;
    Size log_at_ = 0;
    // The first writing since it was opened begins the log anew.
    bool is_first_ = true;
    Size sequence_ = 1;
    Size generation_ = 0;
    Size since_ = 0;
    Size whole_ = 0;

    std::vector<Ref<Node>> touched_;
    std::map<Directory*, std::pair<Ref<Directory>, std::set<std::string, std::less<>>>> names_;
    std::vector<Range> freed_;
    std::vector<Wanted> wanted_;
    std::vector<Saved> stranded_;  // what a medium that failed did not take

    Size due_ = kForever;  // when what changed is to be written
    Size asked_ = 0;
    Size settled_ = 0;
    int refused_ = kOk;  // what came of the last writing
    bool lost_ = false;  // the medium failed: nothing is written any more
    bool finishing_ = false;
    mutable bool is_running_ = false;

    Queue served_;            // tasks that wait for parts, or for everything being written
    std::uint32_t turn_ = 0;  // the same for the page's worker, which is no task
    std::uint32_t word_ = 0;  // this worker waits at it
    Urgent urgent_;
    std::uint32_t urgent_word_ = 0;  // nothing, one is there, or it is done
};

Store& store();

}  // namespace okweb
