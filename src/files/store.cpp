module openkal.web;
import std;
import :host;
import :object;
import :process;
import :space;
import :store;
import :sync;
import :types;
import :volume;

namespace okweb {

namespace {

constexpr Size kSupers = 2 * Store::kUnit;
constexpr Size kSector = 512;  // a batch begins at one
constexpr Size kDelay = 1'000'000'000;
constexpr Size kGrowth = Size{4} << 20;
constexpr Size kReserve = Size{8} << 20;  // room the log finds when files have taken all the rest
constexpr std::uint32_t kForm = 1;
constexpr std::array<char, 8> kMagic{'o', 'k', 'w', 'e', 'b', 'v', 'o', 'l'};
constexpr std::uint32_t kBatch = 0x62776b6f;
constexpr Size kBatches = 2;  // that one writing has at most

struct Super {
    std::array<char, 8> magic{};
    std::uint32_t form = 0;
    std::uint32_t sum = 0;
    std::uint64_t generation = 0;
    std::uint64_t at = 0;
    std::uint64_t size = 0;
    std::uint64_t sequence = 0;
};
static_assert(sizeof(Super) == 48);

struct Head {
    std::uint32_t magic = 0;
    std::uint32_t size = 0;
    std::uint64_t sequence = 0;
    std::uint32_t sum = 0;
    std::uint32_t zero = 0;
};
static_assert(sizeof(Head) == 24);

enum class Entry : std::uint8_t { node = 1, part, name, unname, gone, onward };

constexpr Size rounded(Size size, Size to) {
    return (size + to - 1) / to * to;
}

// CRC-32C, eight bytes at a time.
constexpr auto kSums = [] {
    std::array<std::array<std::uint32_t, 256>, 8> sums{};
    for (std::uint32_t byte = 0; byte < 256; ++byte) {
        std::uint32_t sum = byte;
        for (int bit = 0; bit < 8; ++bit)
            sum = sum >> 1 ^ (sum & 1 ? 0x82f63b78 : 0);
        sums[0][byte] = sum;
    }
    for (std::size_t table = 1; table < sums.size(); ++table)
        for (std::size_t byte = 0; byte < 256; ++byte)
            sums[table][byte] = sums[table - 1][byte] >> 8 ^ sums[0][sums[table - 1][byte] & 0xff];
    return sums;
}();

std::uint32_t sum_of(std::string_view bytes, std::uint32_t before = 0) {
    std::uint32_t sum = ~before;
    while (bytes.size() >= 8) {
        std::array<std::uint32_t, 2> words;
        std::memcpy(words.data(), bytes.data(), 8);
        words[0] ^= sum;
        sum = 0;
        for (std::size_t byte = 0; byte < 4; ++byte)
            sum ^= kSums[7 - byte][words[0] >> 8 * byte & 0xff] ^
                   kSums[3 - byte][words[1] >> 8 * byte & 0xff];
        bytes.remove_prefix(8);
    }
    for (const char byte : bytes)
        sum = sum >> 8 ^ kSums[0][(sum ^ static_cast<unsigned char>(byte)) & 0xff];
    return ~sum;
}

template <class Value>
std::string_view bytes_of(const Value& value) {
    return {reinterpret_cast<const char*>(&value), sizeof value};
}

// Entries of the log: numbers of seven bits a byte, the least first, and texts by their length.
class Writer {
public:
    void entry(Entry kind) {
        bytes.push_back(static_cast<char>(kind));
    }
    void number(Size value) {
        for (; value > 0x7f; value >>= 7)
            bytes.push_back(static_cast<char>(value | 0x80));
        bytes.push_back(static_cast<char>(value));
    }
    void text(std::string_view text) {
        number(text.size());
        bytes += text;
    }
    std::string bytes;
};

class Reader {
public:
    explicit Reader(std::string_view bytes) : left_(bytes) {}
    bool is_done() const {
        return left_.empty() || failed_;
    }
    bool failed() const {
        return failed_;
    }
    Size number() {
        Size value = 0;
        for (unsigned shift = 0; shift < 64 && !left_.empty(); shift += 7) {
            const auto byte = static_cast<unsigned char>(left_.front());
            left_.remove_prefix(1);
            value |= Size{byte & 0x7fu} << shift;
            if (byte < 0x80)
                return value;
        }
        failed_ = true;
        return 0;
    }
    std::string_view text() {
        const Size size = number();
        failed_ |= size > left_.size();
        if (failed_)
            return {};
        const std::string_view text = left_.substr(0, static_cast<std::size_t>(size));
        left_.remove_prefix(text.size());
        return text;
    }
private:
    std::string_view left_;
    bool failed_ = false;
};

// A batch as it lies in the log.
std::string sealed(std::string_view entries, Size sequence) {
    Head head{.magic = kBatch,
              .size = static_cast<std::uint32_t>(entries.size()),
              .sequence = sequence};
    head.sum = sum_of(entries, sum_of(bytes_of(head)));
    std::string whole(bytes_of(head));
    whole += entries;
    whole.resize(static_cast<std::size_t>(rounded(whole.size(), kSector)));
    return whole;
}

Size size_in_log(const Writer& batch) {
    return rounded(sizeof(Head) + batch.bytes.size(), kSector);
}

void write_node(Writer& batch, Node& node) {
    batch.entry(Entry::node);
    batch.number(node.identity);
    batch.number(static_cast<Size>(node.kind));
    batch.number((node.writable ? 1u : 0u) | (node.executable ? 2u : 0u));
    batch.number(node.modified);
    batch.number(node.changed);
    if (node.kind == kind::file)
        batch.number(static_cast<File&>(node).contents.size());
    else if (node.kind == kind::link)
        batch.text(static_cast<Link&>(node).target);
}

void write_part(Writer& batch, const File& file, Size index, const Contents::Part& part) {
    batch.entry(Entry::part);
    batch.number(file.identity);
    batch.number(index);
    batch.number(part.place);
    batch.number(part.size);
}

void write_name(Writer& batch, const Directory& directory, std::string_view called,
                const Node* node) {
    batch.entry(node ? Entry::name : Entry::unname);
    batch.number(directory.identity);
    if (node)
        batch.number(node->identity);
    batch.text(called);
}

Contents* contents_of(Node& node) {
    return node.kind == kind::file ? &static_cast<File&>(node).contents : nullptr;
}

}  // namespace

Store& store() {
    static Store* const one = new Store;
    return *one;
}

// --- what the volume tells -----------------------------------------------------------------------

void Store::touch(Node& node) {
    if (!medium_ || node.is_touched)
        return;
    node.is_touched = true;
    touched_.push_back(Ref(&node));
    if (due_ == kForever) {
        due_ = host::monotonic() + kDelay;
        stir();
    }
}

void Store::name(Directory& directory, std::string_view called) {
    if (!medium_)
        return;
    auto& [held, names] = names_[&directory];
    held = Ref(&directory);
    names.emplace(called);
}

void Store::release(const Node& of, std::uint32_t place, Size had, Size size) {
    const Size from = rounded(size, kUnit);
    const Size to = rounded(had, kUnit);
    if (!medium_ || from >= to)
        return;
    // What the medium has says where the parts of a recorded file are, until the next writing is
    // over. Of one that is not it says nothing; and no place is given out before that either.
    if (of.is_recorded)
        freed_.push_back({place * kUnit + from, to - from});
    else
        space_.give_back(place * kUnit + from, to - from);
}

bool Store::load(std::uint32_t place, std::span<std::byte> to) {
    if (!medium_ || !place)
        return false;
    if (!is_running_)
        return medium_->read(place * kUnit, to);
    constexpr Size kLookAgain = 5'000'000;
    std::atomic_ref<std::uint32_t> word(urgent_word_);
    // Whoever asked before was ended as it waited; what it asked for is done with first.
    while (word.load() == 1)
        word::wait(urgent_word_, 1, kLookAgain);
    urgent_ = {place, to, false};
    word.store(1);
    stir();
    nudge_lock();
    while (word.load() == 1)
        word::wait(urgent_word_, 1, kLookAgain);
    return urgent_.done;
}

// --- waiting -------------------------------------------------------------------------------------

void Store::stir() {
    std::atomic_ref<std::uint32_t>(word_).fetch_add(1);
    word::wake(word_, 1);
}

void Store::tell_all() {
    served_.wake_all();
    std::atomic_ref<std::uint32_t>(turn_).fetch_add(1);
    word::wake(turn_, 1);
}

bool Store::wait(Holding held) {
    if (!is_running_)
        return false;
    if (held.guard)
        return served_.wait(*held.guard, kForever) == Waited::woken;
    const std::uint32_t seen = turn_;
    held.page->open();
    word::wait(turn_, seen, kForever);
    held.page->close();
    return true;
}

int Store::fetch(Holding held, File& of, Size offset, Size size, bool writes, bool& waited) {
    constexpr Size kPart = Contents::kPart;
    constexpr Size kAhead = 8;
    constexpr int kRounds = 3;
    if (!medium_ || !size)
        return kOk;
    const Ref<File> file(&of);
    for (int round = 0; round < kRounds; ++round) {
        std::vector<Contents::Part>& parts = file->contents.parts();
        const Size last = (offset + size - 1) / kPart;
        bool lacks = false;
        for (Size index = offset / kPart; index < parts.size() && index <= last + kAhead; ++index) {
            if (index > last && (!lacks || writes))
                break;
            const Contents::Part& part = parts[index];
            const Size begin = index * kPart;
            // A write leaves nothing of a part it covers.
            if (writes && offset <= begin && offset + size >= begin + part.size)
                continue;
            if (!part.size || part.block)
                continue;
            wanted_.push_back({file, index});
            lacks = true;
        }
        if (!lacks)
            return kOk;
        stir();
        waited = true;
        if (!wait(held))
            return is_running_ ? kAgain : kOk;
    }
    return kOk;
}

int Store::make_room(Holding held, Size size, bool& waited) {
    if (!medium_)
        return kOk;
    const Size most = volume().limit() / 4 * 3;
    if (refused_ != kNoSpace && volume().make_room(size, most))
        return kOk;
    waited = true;
    const int error = settle(held);
    if (error)
        return error;
    // What is still in memory is of files without a name, which are nowhere else.
    volume().make_room(size, most);
    return kOk;
}

Size Store::ask() {
    ++asked_;
    stir();
    return asked_;
}

int Store::settle(Holding held) {
    if (!medium_)
        return kOk;
    const Size ticket = ask();
    while (settled_ < ticket)
        if (!wait(held))
            return is_running_ ? kAgain : refused_;
    return refused_;
}

// --- the worker ----------------------------------------------------------------------------------

void Store::serve_urgent() {
    std::atomic_ref<std::uint32_t> word(urgent_word_);
    if (word.load() != 1)
        return;
    urgent_.done = medium_->read(urgent_.place * kUnit, urgent_.to);
    word.store(2);
    word::wake(urgent_word_, 1);
}

void Store::serve() {
    serve_urgent();
    struct Reading {
        Ref<File> file;
        Ref<Block> block;
        Size index;
        std::uint32_t place;
        Size size;
        bool done = false;
    };
    const auto urgent = [this] { serve_urgent(); };
    std::vector<Reading> readings;
    {
        const Outside lock(kStore, urgent);
        if (wanted_.empty())
            return;
        for (const auto& [file, index] : std::exchange(wanted_, {})) {
            const std::vector<Contents::Part>& parts = file->contents.parts();
            if (index >= parts.size() || !parts[index].place || parts[index].block)
                continue;
            const Contents::Part& part = parts[index];
            if (Ref<Block> block = Block::of(std::bit_ceil(Size{part.size})))
                readings.push_back({file, std::move(block), index, part.place, part.size});
        }
    }
    for (Reading& reading : readings) {
        reading.done =
            medium_->read(reading.place * kUnit,
                          {reading.block->bytes.get(), static_cast<std::size_t>(reading.size)});
        serve_urgent();
    }
    const Outside lock(kStore, urgent);
    for (Reading& reading : readings) {
        std::vector<Contents::Part>& parts = reading.file->contents.parts();
        if (!reading.done || reading.index >= parts.size())
            continue;
        // It may have been written to in the meantime, or cut off.
        Contents::Part& part = parts[reading.index];
        if (part.block || part.place != reading.place || part.size > reading.size)
            continue;
        part.block = std::move(reading.block);
        volume().keep(*part.block, reading.file->contents, reading.index);
    }
    readings.clear();
    tell_all();
}

void Store::run() {
    for (;;) {
        const std::uint32_t seen = std::atomic_ref<std::uint32_t>(word_).load();
        serve();
        Size left = kForever;
        bool ends = false;
        {
            const Outside lock(kStore, [this] { serve_urgent(); });
            const Size now = host::monotonic();
            ends = finishing_;
            if (ends || asked_ > settled_ || due_ <= now)
                left = 0;
            else if (due_ != kForever)
                left = due_ - now;
        }
        if (left)
            word::wait(word_, seen, left);
        else
            commit();
        if (ends)
            break;
    }
    const Outside lock(kStore, [this] { serve_urgent(); });
    is_running_ = false;
    tell_all();
}

void Store::finish() {
    finishing_ = true;
    stir();
}

// --- writing -------------------------------------------------------------------------------------

std::vector<Ref<Node>> Store::all_nodes() const {
    std::vector<Ref<Node>> all{Ref<Node>(&volume().root())};
    for (const auto& [called, node] : volume().unfinished().all())
        all.push_back(node);
    std::set<const Node*> met;  // those with several names
    for (std::size_t at = 0; at < all.size(); ++at) {
        if (all[at]->kind != kind::directory)
            continue;
        const Ref<Directory> directory = all[at].as<Directory>();
        for (const auto& [called, node] : directory->all())
            if (node->names == 1 || met.insert(node.get()).second)
                all.push_back(node);
    }
    return all;
}

// Gives the parts that changed a place of their own.
int Store::place_parts(std::span<const Ref<Node>> nodes, std::vector<Saved>& saved) {
    for (const Ref<Node>& node : nodes) {
        Contents* const contents = contents_of(*node);
        if (!contents)
            continue;
        for (const std::uint32_t index : contents->noted()) {
            Contents::Part& part = contents->parts()[index];
            if (!part.size || part.place)
                continue;
            const Size at = space_.taken() + part.size + kReserve + 2 * whole_ > most_
                                ? 0
                                : space_.take(part.size, kUnit);
            if (!at)
                return kNoSpace;
            part.place = static_cast<std::uint32_t>(at / kUnit);
            saved.push_back({node.as<File>(), part.block, index, at, part.size});
        }
    }
    return kOk;
}

void Store::undo(std::vector<Saved>& saved) {
    for (const Saved& one : saved) {
        one.file->contents.parts()[one.index].place = 0;
        space_.give_back(one.at, one.size);
    }
    saved.clear();
}

// The medium is as long as what is given out of it.
int Store::grow() {
    const Size end = space_.end();
    if (end <= size_)
        return kOk;
    for (const Size size : {rounded(end, kGrowth), end})
        if (medium_->resize(size)) {
            size_ = size;
            return kOk;
        }
    return kNoSpace;
}

int Store::settled_with(int error, Size answers) {
    refused_ = error;
    settled_ = answers;
    due_ = kForever;
    if (error && !lost_)
        due_ = host::monotonic() + kDelay;
    tell_all();
    return error;
}

int Store::commit() {
    const auto urgent = [this] { serve_urgent(); };
    std::vector<Saved> saved;
    std::vector<Range> freed;
    std::vector<std::pair<Size, std::string>> log;
    bool whole = false;
    Size answers = 0;
    {
        const Outside lock(kStore, urgent);
        answers = asked_;
        if (lost_)
            return settled_with(kIo, answers);
        if (touched_.empty() && names_.empty())
            return settled_with(kOk, answers);
        whole = is_first_ || since_ > std::max(least_log_, 2 * whole_);
        std::vector<Ref<Node>> nodes = whole ? all_nodes() : touched_;
        std::erase_if(nodes, [](const Ref<Node>& node) { return node->names == 0; });

        // Nothing is changed for good before all of it has a place.
        if (const int error = place_parts(nodes, saved)) {
            undo(saved);
            return settled_with(error, answers);
        }
        Writer batch;
        for (const Ref<Node>& node : nodes) {
            write_node(batch, *node);
            Contents* const contents = contents_of(*node);
            if (!contents)
                continue;
            const File& file = static_cast<const File&>(*node);
            if (whole) {
                for (Size index = 0; index < contents->parts().size(); ++index)
                    if (contents->parts()[index].size)
                        write_part(batch, file, index, contents->parts()[index]);
            } else {
                for (const std::uint32_t index : contents->noted())
                    write_part(batch, file, index, contents->parts()[index]);
            }
        }
        if (whole) {
            for (const Ref<Node>& node : nodes)
                if (node->kind == kind::directory)
                    for (const auto& [called, child] : static_cast<Directory&>(*node).all())
                        write_name(batch, static_cast<Directory&>(*node), called, child.get());
        } else {
            for (const auto& [directory, entry] : names_)
                if (directory->names)
                    for (const std::string& called : entry.second)
                        write_name(batch, *directory, called, directory->find(called));
            for (const Ref<Node>& node : touched_)
                if (!node->names && node->is_recorded) {
                    batch.entry(Entry::gone);
                    batch.number(node->identity);
                }
        }

        // Its place in the log: behind the last one, or in a segment of its own, which the last one
        // or a superblock leads to.
        const Size size = size_in_log(batch);
        Range segment = segments_.empty() ? Range{} : segments_.back();
        const bool begins = whole || log_at_ + size + kSector > segment.at + segment.size;
        if (begins) {
            segment.size = rounded(std::max(least_log_ / 4, size + kSector), kUnit);
            segment.at = space_.take(segment.size, kUnit);
        }
        const int error = segment.at ? grow() : kNoSpace;
        if (error) {
            if (begins && segment.at)
                space_.give_back(segment.at, segment.size);
            undo(saved);
            return settled_with(error, answers);
        }

        // From here on it is written.
        freed = std::exchange(freed_, {});
        if (whole) {
            for (const Range& old : segments_)
                freed.push_back(old);
            segments_.clear();
            since_ = 0;
            whole_ = size;
            is_first_ = false;
        } else if (begins) {
            Writer onward;
            onward.entry(Entry::onward);
            onward.number(segment.at);
            onward.number(segment.size);
            log.emplace_back(log_at_, sealed(onward.bytes, sequence_++));
        }
        if (begins) {
            segments_.push_back(segment);
            log_at_ = segment.at;
        }
        log.emplace_back(log_at_, sealed(batch.bytes, sequence_++));
        log_at_ += size;
        if (!whole)
            since_ += size;
        for (const Ref<Node>& node : nodes) {
            node->is_recorded = true;
            if (Contents* const contents = contents_of(*node)) {
                for (const std::uint32_t index : contents->noted())
                    contents->parts()[index].is_noted = false;
                contents->noted().clear();
            }
        }
        for (const Ref<Node>& node : touched_) {
            node->is_touched = false;
            node->is_recorded &= node->names != 0;
        }
        due_ = kForever;
        names_.clear();
        touched_.clear();
    }

    // The parts first: when the log speaks of them they are there.
    bool written = true;
    constexpr std::size_t kSome = 16;
    for (std::size_t at = 0; at < saved.size() && written; ++at) {
        const Saved& one = saved[at];
        // The place is what the batch says, whatever became of the part since.
        written =
            medium_->write(one.at, {one.block->bytes.get(), static_cast<std::size_t>(one.size)});
        if (at % kSome == kSome - 1)
            serve();
    }
    written = written && (saved.empty() || medium_->flush());
    for (const auto& [at, bytes] : log)
        written = written && medium_->write(at, std::as_bytes(std::span(bytes)));
    written = written && medium_->flush();
    if (whole && written) {
        const Range& segment = segments_.back();
        Super super{.magic = kMagic,
                    .form = kForm,
                    .generation = ++generation_,
                    .at = segment.at,
                    .size = segment.size,
                    .sequence = sequence_ - 1};
        super.sum = sum_of(bytes_of(super));
        written = medium_->write(generation_ % 2 * kUnit, std::as_bytes(std::span(&super, 1))) &&
                  medium_->flush();
    }

    const Outside lock(kStore, urgent);
    if (!written) {
        // What was to be written stays in memory, and nothing is written any more: what the medium
        // has is the volume as it was before.
        lost_ = true;
        stranded_ = std::move(saved);
        return settled_with(kIo, answers);
    }
    for (const Range& range : freed)
        space_.give_back(range.at, range.size);
    for (Saved& one : saved) {
        std::vector<Contents::Part>& parts = one.file->contents.parts();
        const bool is_same = one.index < parts.size() && parts[one.index].block == one.block &&
                             parts[one.index].place * kUnit == one.at;
        one.block = {};
        if (is_same)
            volume().keep(*parts[one.index].block, one.file->contents, one.index);
    }
    saved.clear();
    // Room at the end that nothing is in any more goes back.
    constexpr Size kMuch = Size{64} << 20;
    if (const Size end = rounded(space_.end(), kGrowth); whole && end + kMuch < size_)
        if (medium_->resize(end))
            size_ = end;
    const Size due = due_;
    settled_with(kOk, answers);
    due_ = due;
    return kOk;
}

// --- reading what there is -----------------------------------------------------------------------

int Store::open(host::Medium& medium, Size most, bool runs) {
    size_ = medium.size();
    most_ = std::max(most, size_);
    space_.begin(kSupers, most_);
    segments_.clear();
    is_first_ = true;
    sequence_ = 1;
    generation_ = 0;
    since_ = 0;
    whole_ = 0;
    asked_ = settled_ = 0;
    refused_ = kOk;
    lost_ = finishing_ = false;
    due_ = kForever;

    std::array<Super, 2> supers{};
    // The first superblock is written to the second place: where the first is empty and the second
    // is none, a volume was begun and never finished, or nothing ever was.
    bool is_begun = size_ != 0;
    if (size_ >= kSupers) {
        std::array<char, kUnit> first{};
        if (!medium.read(0, std::as_writable_bytes(std::span(first))))
            return kIo;
        is_begun = std::ranges::any_of(first, [](char byte) { return byte != 0; });
        for (std::size_t slot = 0; slot < supers.size(); ++slot) {
            Super& super = supers[slot];
            if (!medium.read(slot * kUnit, std::as_writable_bytes(std::span(&super, 1))))
                return kIo;
            const std::uint32_t sum = std::exchange(super.sum, 0);
            if (super.magic != kMagic || sum != sum_of(bytes_of(super)))
                super = {};
        }
    }
    const Super& super = std::ranges::max(supers, {}, &Super::generation);
    if (!super.generation && !is_begun) {
        medium_ = &medium;
        is_running_ = runs;
        touch(volume().root());
        return kOk;
    }
    int error = super.generation ? super.form == kForm ? kOk : kNotSupported : kInvalid;
    if (!error) {
        generation_ = super.generation;
        sequence_ = super.sequence;
        segments_.push_back({super.at, super.size});
        log_at_ = super.at;
        // Nothing that is read is a change.
        medium_ = nullptr;
        error = read_log(medium);
    }
    medium_ = error ? nullptr : &medium;
    is_running_ = runs && !error;
    return error;
}

void Store::close() {
    medium_ = nullptr;
    segments_.clear();
    touched_.clear();
    names_.clear();
    freed_.clear();
    wanted_.clear();
    stranded_.clear();
}

int Store::read_log(host::Medium& medium) {
    std::map<Size, Ref<Node>> nodes;
    nodes.emplace(volume().root().identity, Ref<Node>(&volume().root()));
    std::string bytes;
    for (bool is_first = true;; is_first = false) {
        const Range segment = segments_.back();
        Head head;
        const Size left = segment.at + segment.size - log_at_;
        // The medium may be shorter than it was made, where that did not last.
        const Size there = size_ - std::min(size_, log_at_);
        if (left < sizeof head || there < sizeof head)
            break;
        if (!medium.read(log_at_, std::as_writable_bytes(std::span(&head, 1))))
            return kIo;
        if (head.magic != kBatch || head.sequence != sequence_ ||
            head.size > std::min(left, there) - sizeof head)
            break;
        bytes.resize(head.size);
        if (!medium.read(log_at_ + sizeof head, std::as_writable_bytes(std::span(bytes))))
            return kIo;
        const std::uint32_t sum = std::exchange(head.sum, 0);
        if (sum != sum_of(bytes, sum_of(bytes_of(head))))
            break;
        const Size size = rounded(sizeof head + bytes.size(), kSector);
        log_at_ += size;
        ++sequence_;
        (is_first ? whole_ : since_) += size;
        if (!apply(bytes, nodes))
            return kInvalid;
    }
    // A superblock is written after the log it leads to.
    if (!whole_)
        return kInvalid;
    // Of a writing that was cut off a later batch may be there without an earlier one. None that is
    // written from here on has the number of one of those.
    sequence_ += kBatches;
    identities_from(nodes.rbegin()->first + 1);
    nodes.clear();
    for (const Ref<Node>& node : all_nodes()) {
        node->is_recorded = true;
        if (Contents* const contents = contents_of(*node))
            for (const Contents::Part& part : contents->parts())
                if (part.place && !space_.take_at(part.place * kUnit, part.size))
                    return kInvalid;
    }
    for (const Range& segment : segments_)
        if (!space_.take_at(segment.at, segment.size))
            return kInvalid;
    return kOk;
}

bool Store::apply(std::string_view entries, std::map<Size, Ref<Node>>& nodes) {
    Reader reader(entries);
    const auto node_of = [&](Size identity, int kind) -> Node* {
        const auto found = nodes.find(identity);
        return found != nodes.end() && (kind == 0 || found->second->kind == kind)
                   ? found->second.get()
                   : nullptr;
    };
    while (!reader.is_done()) {
        switch (static_cast<Entry>(reader.number())) {
            case Entry::node:
                {
                    const Size identity = reader.number();
                    const Size sort = reader.number();
                    Ref<Node>& node = nodes[identity];
                    if (!node) {
                        if (sort == kind::file)
                            node = made<File>();
                        else if (sort == kind::directory)
                            node = made<Directory>();
                        else if (sort == kind::link)
                            node = made<Link>(std::string{});
                        else if (sort == kind::other)
                            node = made<Meeting>();
                        else
                            return false;
                        node->identity = identity;
                    }
                    if (static_cast<Size>(node->kind) != sort)
                        return false;
                    const Size flags = reader.number();
                    node->writable = flags & 1;
                    node->executable = flags & 2;
                    node->modified = reader.number();
                    node->changed = reader.number();
                    if (Contents* const contents = contents_of(*node)) {
                        const Size size = reader.number();
                        if (size > Contents::kLongest)
                            return false;
                        contents->restore(size);
                    } else if (sort == kind::link) {
                        static_cast<Link&>(*node).target = reader.text();
                    }
                    break;
                }
            case Entry::part:
                {
                    Node* const node = node_of(reader.number(), kind::file);
                    const Size index = reader.number();
                    const Size place = reader.number();
                    const Size size = reader.number();
                    if (!node || size > Contents::kPart ||
                        place > std::numeric_limits<std::uint32_t>::max())
                        return false;
                    std::vector<Contents::Part>& parts = static_cast<File&>(*node).contents.parts();
                    if (index >= parts.size() || (size != 0) != (place != 0))
                        return false;
                    parts[index].place = static_cast<std::uint32_t>(place);
                    parts[index].size = static_cast<std::uint32_t>(size);
                    break;
                }
            case Entry::name:
                {
                    Node* const directory = node_of(reader.number(), kind::directory);
                    Node* const node = node_of(reader.number(), 0);
                    const std::string_view called = reader.text();
                    if (!directory || !node || called.empty())
                        return false;
                    static_cast<Directory&>(*directory).restore(called, Ref(node));
                    break;
                }
            case Entry::unname:
                {
                    Node* const directory = node_of(reader.number(), kind::directory);
                    const std::string_view called = reader.text();
                    if (!directory)
                        return false;
                    static_cast<Directory&>(*directory).restore(called, {});
                    break;
                }
            case Entry::gone:
                nodes.erase(reader.number());
                break;
            case Entry::onward:
                {
                    const Size at = reader.number();
                    const Size size = reader.number();
                    segments_.push_back({at, size});
                    log_at_ = at;
                    break;
                }
            default:
                return false;
        }
    }
    return !reader.failed();
}

}  // namespace okweb
