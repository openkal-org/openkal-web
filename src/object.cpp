module openkal.web;
import std;
import :object;
import :types;

namespace okweb {

Word Handles::add(Handle kind, Ref<Object> object) {
    std::uint32_t index = 0;
    if (free_.empty()) {
        index = static_cast<std::uint32_t>(places_.size());
        places_.emplace_back();
    } else {
        index = free_.back();
        free_.pop_back();
    }
    Place& place = places_[index];
    place.kind = kind;
    place.object = std::move(object);
    ++place.given;
    return static_cast<Word>(Size{place.given} << kPlaceBits | (index + 1));
}

const Handles::Place* Handles::at(Handle kind, Word number) const {
    const Size index = (as_size(number) & ((Size{1} << kPlaceBits) - 1)) - 1;
    if (index >= places_.size())
        return nullptr;
    const Place& place = places_[index];
    if (place.kind != kind || place.given != as_size(number) >> kPlaceBits)
        return nullptr;
    return &place;
}

Object* Handles::find(Handle kind, Word number) const {
    const Place* const place = at(kind, number);
    return place ? place->object.get() : nullptr;
}

Ref<Object> Handles::remove(Handle kind, Word number) {
    const Place* const found = at(kind, number);
    if (!found)
        return {};
    Place& place = places_[static_cast<std::size_t>(found - places_.data())];
    place.kind = Handle::none;
    free_.push_back(static_cast<std::uint32_t>(found - places_.data()));
    return std::exchange(place.object, {});
}

void Handles::remove_all(Handle kind) {
    for (std::size_t index = 0; index < places_.size(); ++index)
        if (Place& place = places_[index]; place.kind == kind && place.object) {
            place.object = {};
            place.kind = Handle::none;
            free_.push_back(static_cast<std::uint32_t>(index));
        }
}

std::vector<Ref<Object>> Handles::remove_all() {
    std::vector<Ref<Object>> all;
    for (Place& place : places_)
        if (place.object)
            all.push_back(std::exchange(place.object, {}));
    places_.clear();
    free_.clear();
    return all;
}

}  // namespace okweb
