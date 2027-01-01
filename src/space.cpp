module openkal.web;
import std;
import :space;
import :types;

namespace okweb {

namespace {

constexpr Size rounded(Size size, Size unit) {
    return (size + unit - 1) / unit * unit;
}

}  // namespace

void Ranges::add(Size begin, Size size) {
    if (!size)
        return;
    Size end = begin + size;
    auto range = all_.upper_bound(begin);
    if (range != all_.begin() && std::prev(range)->second >= begin)
        --range;
    while (range != all_.end() && range->first <= end) {
        begin = std::min(begin, range->first);
        end = std::max(end, range->second);
        size_ -= range->second - range->first;
        range = all_.erase(range);
    }
    all_.emplace_hint(range, begin, end);
    size_ += end - begin;
}

void Ranges::remove(Size begin, Size size) {
    const Size end = begin + size;
    while (const Range cut = part(begin, end)) {
        const auto range = std::prev(all_.upper_bound(cut.begin));
        const Size after = range->second;
        if (range->first == cut.begin)
            all_.erase(range);
        else
            range->second = cut.begin;
        if (after != cut.end())
            all_.emplace(cut.end(), after);
        size_ -= cut.size;
    }
}

void Ranges::clear() {
    all_.clear();
    size_ = 0;
}

Range Ranges::part(Size from, Size end) const {
    auto range = all_.upper_bound(from);
    if (range != all_.begin() && std::prev(range)->second > from)
        --range;
    if (range == all_.end() || range->first >= end)
        return {};
    const Size begin = std::max(from, range->first);
    return {begin, std::min(end, range->second) - begin};
}

Range Ranges::last() const {
    if (all_.empty())
        return {};
    const auto [begin, end] = *all_.rbegin();
    return {begin, end - begin};
}

std::optional<Size> Ranges::room(Size size, Size alignment) const {
    for (const auto& [begin, end] : all_)
        if (const Size place = rounded(begin, alignment); place < end && size <= end - place)
            return place;
    return std::nullopt;
}

void Space::begin(Size start, Size limit) {
    start = rounded(start, kUnit);
    limit_ = limit / kUnit * kUnit;
    whole_ = limit_ - std::min(start, limit_);
    free_.clear();
    free_.add(start, whole_);
}

Size Space::take(Size size, Size alignment) {
    if (size > limit_ || alignment > limit_)
        return 0;
    size = std::max(rounded(size, kUnit), kUnit);
    const std::optional<Size> place = free_.room(size, std::max(alignment, kUnit));
    if (!place)
        return 0;
    free_.remove(*place, size);
    return *place;
}

bool Space::take_at(Size address, Size size) {
    size = rounded(size, kUnit);
    if (free_.part(address, address + size).size != size)
        return false;
    free_.remove(address, size);
    return true;
}

Size Space::end() const {
    const Range last = free_.last();
    return last && last.end() == limit_ ? last.begin : limit_;
}

void Space::give_back(Size address, Size size) {
    free_.add(address, std::max(rounded(size, kUnit), kUnit));
}

namespace {

// The first of two parts.
Range first(Range one, Range other) {
    return !other || (one && one.begin < other.begin) ? one : other;
}

}  // namespace

void Backing::add(Size begin, Size size) {
    cleared(begin, size);
    used_.add(begin, size);
    most_ = std::max(most_, used_.size());
}

void Backing::remove(Size begin, Size size) {
    while (const Range part = used_.part(begin, begin + size)) {
        left_.add(part.begin, part.size);
        used_.remove(part.begin, part.size);
    }
}

void Backing::add_foreign(Size begin, Size size) {
    foreign_.add(begin, size);
    for (Range part = used_.part(begin, begin + size); part;
         part = used_.part(part.end(), begin + size))
        foreign_.remove(part.begin, part.size);
}

void Backing::cleared(Size begin, Size size) {
    left_.remove(begin, size);
    foreign_.remove(begin, size);
}

void Backing::all_cleared() {
    left_.clear();
    foreign_.clear();
}

Range Backing::left(Size from, Size end) const {
    return first(left_.part(from, end), foreign_.part(from, end));
}

Range Backing::written(Size from) const {
    constexpr Size kEnd = std::numeric_limits<Size>::max();
    return first(used_.part(from, kEnd), left_.part(from, kEnd));
}

}  // namespace okweb
