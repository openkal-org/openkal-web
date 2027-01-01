// Ranges of addresses: a volume's medium and a program's memory, as they are given out.
export module openkal.web:space;
import std;
import :types;

export namespace okweb {

struct Range {
    Size begin = 0;
    Size size = 0;

    Size end() const {
        return begin + size;
    }
    explicit operator bool() const {
        return size != 0;
    }
};

// Addresses, kept as the ranges they make up.
class Ranges {
public:
    void add(Size begin, Size size);
    void remove(Size begin, Size size);
    void clear();
    // The first part that lies at or behind `from' and before `end'; of no size where there is
    // none.
    Range part(Size from, Size end) const;
    // The last range.
    Range last() const;
    // The first range that has room for `size' at a multiple of `alignment': where that begins.
    std::optional<Size> room(Size size, Size alignment) const;
    // Of all of them together.
    Size size() const {
        return size_;
    }
private:
    std::map<Size, Size> all_;  // where one begins and where it ends
    Size size_ = 0;
};

// One range that is given out in parts.
class Space {
public:
    static constexpr Size kUnit = 4096;

    // From where to where the parts may lie.
    void begin(Size start, Size limit);
    // Zero where there is no such range.
    Size take(Size size, Size alignment);
    void give_back(Size address, Size size);
    // This very range; false where a part of it was given out.
    bool take_at(Size address, Size size);
    // Behind here nothing is given out.
    Size end() const;

    Size limit() const {
        return limit_;
    }
    Size taken() const {
        return whole_ - free_.size();
    }
private:
    Ranges free_;
    Size limit_ = 0;
    Size whole_ = 0;
};

// What of a program's memory can be read and written, and what may still hold something of before:
// a page's memory grows at its end, never shrinks, and is used again. All other parts read as zero.
class Backing {
public:
    void add(Size begin, Size size);
    // It is not used any more, and holds what was written.
    void remove(Size begin, Size size);
    // A part that is not used may hold something of a program that had the memory before.
    void add_foreign(Size begin, Size size);
    // Nothing is left in a part that is not used.
    void cleared(Size begin, Size size);
    void all_cleared();

    // The first part of the range that is not used and may hold something.
    Range left(Size from, Size end) const;
    // The first part at or behind `from' that is used or was.
    Range written(Size from) const;
    Size size() const {
        return used_.size();
    }
    Size most() const {
        return most_;
    }
private:
    Ranges used_;
    Ranges left_;
    Ranges foreign_;
    Size most_ = 0;
};

}  // namespace okweb
