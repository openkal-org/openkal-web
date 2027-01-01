// What programs hold: objects with holders counted, and each program's table of handles.
export module openkal.web:object;
import std;
import :types;

export namespace okweb {

// Counted under the lock.
class Object {
public:
    Object() = default;
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;
    virtual ~Object() = default;

    void hold() {
        ++holders_;
    }
    void let_go() {
        if (--holders_ == 0)
            delete this;
    }
    // Whether somebody holds it beside whoever asks.
    bool is_shared() const {
        return holders_ > 1;
    }
private:
    std::uint32_t holders_ = 0;
};

template <class Kind>
class Ref {
public:
    Ref() = default;
    Ref(std::nullptr_t) {}
    explicit Ref(Kind* object) : object_(object) {
        if (object_)
            object_->hold();
    }
    Ref(const Ref& other) : Ref(other.object_) {}
    Ref(Ref&& other) noexcept : object_(std::exchange(other.object_, nullptr)) {}
    template <class Other>
    requires std::derived_from<Other, Kind>
    Ref(const Ref<Other>& other) : Ref(static_cast<Kind*>(other.get())) {}
    Ref& operator=(Ref other) noexcept {
        std::swap(object_, other.object_);
        return *this;
    }
    ~Ref() {
        if (object_)
            object_->let_go();
    }

    Kind* get() const {
        return object_;
    }
    Kind* operator->() const {
        return object_;
    }
    Kind& operator*() const {
        return *object_;
    }
    explicit operator bool() const {
        return object_ != nullptr;
    }
    bool operator==(const Ref& other) const {
        return object_ == other.object_;
    }

    // The same object as the kind it is known to be.
    template <class Other>
    Ref<Other> as() const {
        return Ref<Other>(static_cast<Other*>(object_));
    }
private:
    Kind* object_ = nullptr;
};

template <class Kind, class... Given>
Ref<Kind> made(Given&&... given) {
    return Ref<Kind>(new Kind(std::forward<Given>(given)...));
}

// A handle's number is a place in the table and how often that place was given out before, so a
// handle that was released is known for one.
class Handles {
public:
    Word add(Handle kind, Ref<Object> object);
    // The object, or null where the number is no handle of that kind.
    Object* find(Handle kind, Word number) const;
    template <class Kind>
    Kind* find(Handle kind, Word number) const {
        return static_cast<Kind*>(find(kind, number));
    }
    template <class Kind>
    std::vector<Kind*> all(Handle kind) const {
        std::vector<Kind*> found;
        for (const Place& place : places_)
            if (place.kind == kind)
                found.push_back(static_cast<Kind*>(place.object.get()));
        return found;
    }
    // What the number was, and it is none any more.
    Ref<Object> remove(Handle kind, Word number);
    std::vector<Ref<Object>> remove_all();
    void remove_all(Handle kind);
private:
    struct Place {
        Handle kind = Handle::none;
        std::uint32_t given = 0;
        Ref<Object> object;
    };
    static constexpr unsigned kPlaceBits = 24;
    const Place* at(Handle kind, Word number) const;
    std::vector<Place> places_;
    std::vector<std::uint32_t> free_;
};

}  // namespace okweb
