// What is given out of a range, and what of a program's memory may still hold something.
import std;
import mcpplibs.mtest;
import openkal.web;

using namespace okweb;
using mcpplibs::mtest::UTest;

namespace {

std::vector<std::pair<Size, Size>> parts_of(const Ranges& ranges) {
    std::vector<std::pair<Size, Size>> parts;
    for (Range part = ranges.part(0, ~Size{0}); part; part = ranges.part(part.end(), ~Size{0}))
        parts.emplace_back(part.begin, part.end());
    return parts;
}

using Parts = std::vector<std::pair<Size, Size>>;

}  // namespace

static UTest
    cases{"space", [] {
              using namespace mcpplibs::mtest;

              "ranges that touch are one, and one is cut where a part is taken out"_test = [] {
                  Ranges ranges;
                  ranges.add(10, 10);
                  ranges.add(30, 10);
                  expect(parts_of(ranges) == Parts{{10, 20}, {30, 40}});
                  ranges.add(20, 10);
                  expect(parts_of(ranges) == Parts{{10, 40}});
                  expect(ranges.size() == Size{30});
                  ranges.remove(15, 10);
                  expect(parts_of(ranges) == Parts{{10, 15}, {25, 40}});
                  ranges.add(0, 100);
                  expect(parts_of(ranges) == Parts{{0, 100}});
                  ranges.remove(90, 100);
                  ranges.remove(0, 5);
                  expect(parts_of(ranges) == Parts{{5, 90}});
                  expect(ranges.size() == Size{85});
                  expect(ranges.part(50, 60).begin == Size{50});
                  expect(ranges.part(50, 60).size == Size{10});
                  expect(!ranges.part(90, 200));
                  ranges.remove(0, 1000);
                  expect(parts_of(ranges).empty() && ranges.size() == 0);
              };

              "a range is found at a multiple of what is asked, and given out once"_test = [] {
                  constexpr Size kUnit = Space::kUnit;
                  Space space;
                  space.begin(1, 64 * kUnit);
                  expect(space.take(1, 1) == kUnit);
                  expect(space.take(2 * kUnit, 16 * kUnit) == 16 * kUnit);
                  expect(space.taken() == 3 * kUnit);
                  expect(space.end() == 18 * kUnit);
                  expect(!space.take_at(17 * kUnit, 2 * kUnit));
                  expect(space.take_at(18 * kUnit, 46 * kUnit));
                  expect(space.end() == 64 * kUnit);
                  expect(space.take(20 * kUnit, kUnit) == Size{0});
                  expect(space.take(14 * kUnit, kUnit) == 2 * kUnit);
                  space.give_back(16 * kUnit, 2 * kUnit);
                  expect(space.take(2 * kUnit, kUnit) == 16 * kUnit);
              };

              "a program's memory that was given back may hold something until it is cleared"_test =
                  [] {
                      Backing backing;
                      backing.add(0, 100);
                      backing.add(200, 100);
                      backing.remove(50, 200);
                      expect(backing.size() == Size{100});
                      expect(backing.most() == Size{200});
                      expect(backing.left(0, 1000).begin == Size{50});
                      expect(backing.left(0, 1000).size == Size{50});
                      expect(backing.written(60).begin == Size{60});
                      expect(backing.written(60).size == Size{40});
                      expect(backing.written(100).begin == Size{200});
                      backing.cleared(50, 50);
                      expect(backing.written(60).begin == Size{200});
                      backing.add(200, 10);
                      expect(backing.left(0, 1000).begin == Size{210});
                      backing.all_cleared();
                      expect(backing.written(220).begin == Size{250});
                      expect(!backing.written(300));
                      // Of another program: what this one uses is its own.
                      backing.add_foreign(150, 1000);
                      expect(backing.left(0, 2000).begin == Size{150});
                      expect(backing.left(0, 2000).end() == Size{200});
                      expect(backing.left(210, 2000).begin == Size{210});
                      expect(backing.left(255, 2000).begin == Size{300});
                      expect(!backing.written(300));
                  };
          }};
