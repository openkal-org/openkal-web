module openkal.web;
import std;
import :host;
import :object;
import :process;
import :store;
import :types;
import :volume;

namespace okweb {

namespace {

Size g_identity = 0;

}  // namespace

void identities_from(Size next) {
    g_identity = next - 1;
}

Volume& volume() {
    static Volume* const one = new Volume;
    return *one;
}

// --- nodes ---------------------------------------------------------------------------------------

Node::Node(int of) : kind(of), identity(++g_identity), modified(host::wall()), changed(modified) {}

void Node::was_modified() {
    const Size now = host::wall();
    modified = now;
    changed = std::max(now, changed + 1);
    if (kind == kind::directory)
        static_cast<Directory&>(*this).tell();
    else if (parent)
        parent->tell();
    store().touch(*this);
}

void Node::was_changed() {
    changed = std::max(host::wall(), changed + 1);
    store().touch(*this);
}

// --- contents ------------------------------------------------------------------------------------

Ref<Block> Block::of(Size room) {
    if (!volume().use(room))
        return {};
    std::unique_ptr<std::byte[]> bytes(new (std::nothrow) std::byte[room]);
    if (!bytes) {
        volume().let_go(room);
        return {};
    }
    Ref<Block> block = made<Block>();
    block->bytes = std::move(bytes);
    block->room = room;
    return block;
}

Block::~Block() {
    if (owner)
        volume().forget(*this);
    volume().let_go(room);
}

Contents::~Contents() {
    for (Part& part : parts_)
        let_go(part);
    volume().let_go(parts_.size() * sizeof(Part));
}

// The part's bytes are none any more, in memory and in the store.
void Contents::let_go(Part& part) {
    if (part.block)
        volume().forget(*part.block);
    if (part.place)
        store().release(node_, part.place, part.size);
    part.block = {};
    part.size = 0;
    part.place = 0;
}

void Contents::note(Size index) {
    Part& part = parts_[index];
    if (part.is_noted || !store().is_there())
        return;
    part.is_noted = true;
    noted_.push_back(static_cast<std::uint32_t>(index));
    store().touch(node_);
}

// The bytes of a part that has some; null where the store cannot give them.
const std::byte* Contents::bytes(Size index) {
    Part& part = parts_[index];
    if (!part.block) {
        Ref<Block> block = Block::of(std::min(kPart, std::bit_ceil(Size{part.size})));
        if (!block || !store().load(part.place, {block->bytes.get(), part.size}))
            return nullptr;
        part.block = std::move(block);
    }
    if (part.place && !part.block->is_shared())
        volume().keep(*part.block, *this, index);
    return part.block->bytes.get();
}

namespace {

constexpr Size kZeros = 4096;
constexpr std::byte kNothing[kZeros] = {};

}  // namespace

int Contents::give(Size offset, Size size, Size to) {
    while (size) {
        const Size index = offset / kPart;
        const Size within = offset % kPart;
        const Size there = parts_[index].size;
        const std::byte* from = kNothing;
        Size now = std::min({size, kPart - within, kZeros});
        if (within < there) {
            const std::byte* const all = bytes(index);
            if (!all)
                return kIo;
            from = all + within;
            now = std::min(size, there - within);
        }
        if (!host::write(to, from, now))
            return kInvalid;
        offset += now;
        to += now;
        size -= now;
    }
    return kOk;
}

int Contents::read(Size offset, std::span<std::byte> to) {
    while (!to.empty()) {
        const Size index = offset / kPart;
        const Size within = offset % kPart;
        const Size there = parts_[index].size;
        Size now = std::min<Size>(to.size(), kPart - within);
        if (within < there) {
            const std::byte* const all = bytes(index);
            if (!all)
                return kIo;
            now = std::min(now, there - within);
            std::copy_n(all + within, now, to.data());
        } else {
            std::fill_n(to.data(), now, std::byte{});
        }
        offset += now;
        to = to.subspan(static_cast<std::size_t>(now));
    }
    return kOk;
}

// Puts bytes in a part. What the store has of it stays as it is there: the part is written to
// another place, and the store is told.
int Contents::change(Size index, Size within, Size size, auto&& fill) {
    Part& part = parts_[index];
    const Size end = within + size;
    // Nothing of what the part has stays where all of it is written over.
    const Size kept = within == 0 && end >= part.size ? 0 : part.size;
    if (kept && !bytes(index))
        return kIo;
    // The first part of a small file is as large as the file, and doubles; a part of a larger one
    // is whole at once.
    constexpr Size kLeast = 256;
    const Size room = index == 0 && parts_.size() == 1
                          ? std::min(kPart, std::bit_ceil(std::max({end, kept, kLeast})))
                          : kPart;
    const bool is_written_out = part.block && part.block->is_shared();
    Ref<Block> block = part.block;
    if (!block || block->room < std::max(end, kept) || is_written_out) {
        // The one it has stays while this looks for room, whatever is let go for that.
        const Ref<Block> before = std::exchange(block, Block::of(room));
        if (!block)
            return kNoSpace;
        if (kept)
            std::copy_n(before->bytes.get(), kept, block->bytes.get());
    }
    if (within > kept)
        std::fill(block->bytes.get() + kept, block->bytes.get() + within, std::byte{});
    if (!fill(block->bytes.get() + within))
        return kInvalid;
    const Size had = part.size;
    if (part.place) {
        store().release(node_, part.place, part.size);
        part.place = 0;
    }
    if (part.block)
        volume().forget(*part.block);
    part.block = std::move(block);
    part.size = static_cast<std::uint32_t>(std::max(kept ? had : Size{0}, end));
    note(index);
    return kOk;
}

int Contents::put(Size offset, Size size, auto&& fill) {
    if (offset + size < offset)
        return kInvalid;
    const Size before = size_;
    if (offset + size > size_)
        if (const int error = resize(offset + size))
            return error;
    for (Size done = 0; done < size;) {
        const Size at = offset + done;
        const Size now = std::min(size - done, kPart - at % kPart);
        const int error =
            change(at / kPart, at % kPart, now, [&](std::byte* to) { return fill(to, done, now); });
        if (error) {
            if (size_ > before)
                resize(std::max(before, offset + done));
            return error;
        }
        done += now;
    }
    return kOk;
}

int Contents::take(Size offset, Size size, Size from) {
    return put(offset, size, [&](std::byte* to, Size done, Size now) {
        return host::read(to, from + done, now);
    });
}

int Contents::write(Size offset, std::span<const std::byte> from) {
    return put(offset, from.size(), [&](std::byte* to, Size done, Size now) {
        std::copy_n(from.data() + done, now, to);
        return true;
    });
}

int Contents::resize(Size size) {
    if (size > kLongest)
        return kNoSpace;
    // Parts take room before anything is in them.
    const Size count = (size + kPart - 1) / kPart;
    const Size had = parts_.size();
    if (count > had && !volume().use((count - had) * sizeof(Part)))
        return kNoSpace;
    for (Size index = count; index < had; ++index)
        let_go(parts_[index]);
    if (count < had)
        volume().let_go((had - count) * sizeof(Part));
    // A part that is no more and comes back is another one, whose bytes the store must not give.
    std::erase_if(noted_, [&](std::uint32_t index) { return index >= count; });
    parts_.resize(count);
    if (parts_.capacity() / 2 > count)
        parts_.shrink_to_fit();
    if (store().is_there())
        for (Size index = had; index < count && index < longest_; ++index)
            note(index);
    longest_ = std::max(longest_, count);
    if (size < size_ && size % kPart)
        if (Part& last = parts_.back(); last.size > size % kPart) {
            const Size less = size % kPart;
            if (last.place)
                store().release(node_, last.place, last.size, less);
            last.size = static_cast<std::uint32_t>(less);
            note(count - 1);
        }
    size_ = size;
    return kOk;
}

void Contents::restore(Size size) {
    size_ = size;
    volume().let_go(parts_.size() * sizeof(Part));
    parts_.resize((size + kPart - 1) / kPart);
    volume().hold(parts_.size() * sizeof(Part));
    longest_ = parts_.size();
}

// --- directories ---------------------------------------------------------------------------------

// Somebody may have a node of it open.
Directory::~Directory() {
    for (const auto& [called, node] : names_)
        if (node->parent == this)
            node->parent = nullptr;
}

Node* Directory::find(std::string_view called) const {
    const auto found = names_.find(called);
    return found == names_.end() ? nullptr : found->second.get();
}

void Directory::restore(std::string_view called, Ref<Node> node) {
    Ref<Node> before;
    if (const auto found = names_.find(called); found != names_.end()) {
        before = std::move(found->second);
        names_.erase(found);
        if (before->parent == this && before->name == called)
            before->parent = nullptr;
        --before->names;
        store().touch(*before);
    }
    if (!node)
        return;
    node->parent = this;
    node->name = called;
    ++node->names;
    names_.emplace(called, std::move(node));
}

void Directory::add(std::string_view called, Ref<Node> node) {
    store().touch(*node);
    store().name(*this, called);
    restore(called, std::move(node));
    was_modified();
}

Ref<Node> Directory::remove(std::string_view called) {
    const auto found = names_.find(called);
    if (found == names_.end())
        return {};
    Ref<Node> node = std::move(found->second);
    names_.erase(found);
    // A file with another name is still there, and is asked for by that one.
    if (node->parent == this && node->name == called)
        node->parent = nullptr;
    --node->names;
    store().touch(*node);
    store().name(*this, called);
    was_modified();
    return node;
}

const std::pair<const std::string, Ref<Node>>* Directory::after(std::string_view called) const {
    const auto next = names_.upper_bound(called);
    return next == names_.end() ? nullptr : &*next;
}

const std::pair<const std::string, Ref<Node>>* Directory::first() const {
    return names_.empty() ? nullptr : &*names_.begin();
}

// --- names ---------------------------------------------------------------------------------------

Volume::Volume() {
    clear();
}

void Volume::clear() {
    identities_from(1);
    root_ = made<Directory>();
    root_->names = 1;
    unfinished_ = made<Directory>();
}

bool Volume::use(Size bytes) {
    if (!make_room(bytes, limit_))
        return false;
    hold(bytes);
    return true;
}

bool Volume::make_room(Size bytes, Size most) {
    while (used_ + bytes > most) {
        if (!oldest_)
            return false;
        // Nobody else holds it: the block is gone with this.
        oldest_->owner->parts()[oldest_->index].block = {};
    }
    return true;
}

void Volume::keep(Block& block, Contents& owner, Size index) {
    if (block.owner && newest_ == &block)
        return;
    forget(block);
    block.owner = &owner;
    block.index = index;
    block.before = newest_;
    (newest_ ? newest_->after : oldest_) = &block;
    newest_ = &block;
}

void Volume::forget(Block& block) {
    if (!block.owner)
        return;
    (block.before ? block.before->after : oldest_) = block.after;
    (block.after ? block.after->before : newest_) = block.before;
    block.owner = nullptr;
    block.before = nullptr;
    block.after = nullptr;
}

Volume::Found Volume::find(Directory& from, std::string_view name, Way way) {
    Found refused;
    refused.error = kInvalid;
    if (name.empty() || name.size() > kNameLimit || name.front() == '/')
        return refused;
    if (name.contains('\0'))
        return refused;
    for (const auto part : std::views::split(name, '/'))
        if (std::string_view(part) == "..")
            return refused;
    return walk(from, name, way);
}

Volume::Found Volume::walk(Directory& from, std::string_view name, Way way) {
    // What is left to walk, the next component last.
    std::vector<std::string> left;
    const auto push = [&](std::string_view path) {
        const std::size_t at = left.size();
        for (const auto part : std::views::split(path, '/')) {
            const std::string_view component(part);
            if (!component.empty() && component != ".")
                left.emplace_back(component);
        }
        std::reverse(left.begin() + static_cast<std::ptrdiff_t>(at), left.end());
    };
    Found found;
    found.directory = Ref(name.starts_with('/') ? root_.get() : &from);
    found.node = found.directory;
    push(name);
    // A name that ends in a separator is a directory's.
    const bool wants_directory = name.ends_with('/');
    for (int followed = 0; !left.empty();) {
        const std::string component = std::move(left.back());
        left.pop_back();
        if (!found.node) {
            found.error = kNotFound;
            return found;
        }
        if (found.node->kind != kind::directory) {
            found.error = kNotDirectory;
            return found;
        }
        Ref<Directory> directory = found.node.as<Directory>();
        if (component == "..") {
            const Directory* at = directory.get();
            if (way.covers)
                if (const auto covered = way.covers->beneath.find(at);
                    covered != way.covers->beneath.end())
                    at = covered->second;
            if (at->parent)
                directory = Ref(at->parent);
            found = {.directory = directory, .name = {}, .node = directory};
            continue;
        }
        if (component.size() > kComponentLimit) {
            found.error = kInvalid;
            return found;
        }
        Ref<Node> node(directory->find(component));
        if (way.covers && node && node->kind == kind::directory)
            if (const auto over = way.covers->there.find(static_cast<const Directory*>(node.get()));
                over != way.covers->there.end())
                node = over->second.as<Node>();
        const bool last = left.empty();
        if (node && node->kind == kind::link && (!last || way.follow_last || wants_directory)) {
            if (way.no_links) {
                found.error = kPermission;
                return found;
            }
            if (++followed > kLinksFollowed) {
                found.error = kIo;
                return found;
            }
            const std::string& target = static_cast<Link&>(*node).target;
            push(target);
            if (target.starts_with('/'))
                directory = root_;
            found = {.directory = directory, .name = {}, .node = directory};
            continue;
        }
        found = {.directory = directory, .name = component, .node = node};
    }
    if (wants_directory && found.node && found.node->kind != kind::directory)
        found.error = kNotDirectory;
    // Nothing is there, or can be put there, in a directory that was removed.
    if (!found.node && !found.directory->names)
        found.error = kNotFound;
    return found;
}

std::string Volume::path(const Node& node) const {
    if (&node == root_.get())
        return "/";
    std::string path;
    for (const Node* at = &node; at && at != root_.get(); at = at->parent)
        path = "/" + at->name + path;
    return path;
}

Ref<Directory> Volume::make_directories(std::string_view path) {
    Ref<Directory> at = root_;
    for (const auto part : std::views::split(path, '/')) {
        const std::string_view component(part);
        if (component.empty())
            continue;
        Node* node = at->find(component);
        if (!node) {
            at->add(component, made<Directory>());
            node = at->find(component);
        }
        if (node->kind != kind::directory)
            return {};
        at = Ref(static_cast<Directory*>(node));
    }
    return at;
}

}  // namespace okweb
