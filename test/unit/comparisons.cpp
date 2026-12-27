#include <ankerl/svector.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#if ANKERL_SVECTOR_HAS_THREE_WAY_COMPARISON
#    include <compare>
#    include <concepts>
#    include <memory>
#endif

#include <doctest.h>

template <typename A, typename B>
void cmp(A const& a, B const& b, bool eq, bool lt) {
    CHECK(eq == (a == b));
    CHECK(!eq == (a != b));

    if (eq) {
        CHECK(!lt);
        CHECK(!(a < b));
        CHECK(!(a > b));
        CHECK(a <= b);
        CHECK(a >= b);
    } else {
        CHECK(lt == (a < b));
        CHECK(!lt == (a > b));
        CHECK(lt == (a <= b));
        CHECK(!lt == (a >= b));
    }
}
template <typename A, typename B>
void test_equals(A& a, B& b) {
    cmp(a, b, true, false);

    a.push_back(123456);
    cmp(a, b, false, false);
    b.push_back(123455);
    cmp(a, b, false, false);
    b.clear();
    b.push_back(123457);
    cmp(a, b, false, true);

    a.push_back(1);
    cmp(a, b, false, true);
    b.push_back(2);
    cmp(a, b, false, true);
    b.push_back(2);
    cmp(a, b, false, true);

    a.assign({1, 2, 3, 4});
    b.assign({1, 2, 3, 4});
    cmp(a, b, true, false);
    a.reserve(100);
    cmp(a, b, true, false);

    b.resize(1000);
    cmp(a, b, false, true);
    a.resize(1000);
    cmp(a, b, true, false);
}

TEST_CASE("equals_vec") {
    auto a = std::vector<uint64_t>();
    auto b = std::vector<uint64_t>();
    test_equals(a, b);
}

TEST_CASE("equals_svector") {
    auto a = ankerl::svector<uint64_t, 3>();
    auto b = ankerl::svector<uint64_t, 7>();
    test_equals(a, b);
}

namespace {

// Only what std::vector's relational operators need.
struct LessOnly {
    int value;

    friend auto operator==(LessOnly const& a, LessOnly const& b) -> bool {
        return a.value == b.value;
    }
    friend auto operator<(LessOnly const& a, LessOnly const& b) -> bool {
        return a.value < b.value;
    }
};

// Compares everything of up to 3 elements out of values with everything else, and wants what std::vector says.
template <typename T>
void same_as_std_vector(std::vector<T> const& values) {
    auto all = std::vector<std::vector<T>>(1);
    // sorted by size, so the first one with 3 elements ends it
    for (size_t i = 0; all[i].size() < 3; ++i) {
        for (auto const& value : values) {
            auto longer = all[i];
            longer.push_back(value);
            all.push_back(longer);
        }
    }

    for (auto const& va : all) {
        for (auto const& vb : all) {
            // a is on the heap for more than one element (for the larger types), b never is
            auto const a = ankerl::svector<T, 1>(va.begin(), va.end());
            auto const b = ankerl::svector<T, 20>(vb.begin(), vb.end());
            REQUIRE((a == b) == (va == vb));
            REQUIRE((a != b) == (va != vb));
            REQUIRE((a < b) == (va < vb));
            REQUIRE((a <= b) == (va <= vb));
            REQUIRE((a > b) == (va > vb));
            REQUIRE((a >= b) == (va >= vb));
#if ANKERL_SVECTOR_HAS_THREE_WAY_COMPARISON
            static_assert(std::is_same_v<decltype(a <=> b), decltype(va <=> vb)>);
            REQUIRE(((a <=> b) == (va <=> vb)));
#endif
        }
    }
}

} // namespace

TEST_CASE("compare_like_std_vector") {
    same_as_std_vector<int>({-1, 0, 7});
    same_as_std_vector<uint8_t>({0, 1, 200});   // memcmp
    same_as_std_vector<int8_t>({-100, 0, 100}); // not memcmp
    same_as_std_vector<std::string>({"", "a", "long enough that it has to allocate for itself"});
    same_as_std_vector<LessOnly>({{-1}, {0}, {7}});
}

// Without operator<=> in the standard library there is no saying what its std::vector does in C++20.
#if ANKERL_SVECTOR_HAS_THREE_WAY_COMPARISON || __cplusplus < 202002L
TEST_CASE("compare_unordered_like_std_vector") {
    same_as_std_vector<double>({0.0, -0.0, 1.0, std::numeric_limits<double>::quiet_NaN()});
}
#endif

#if ANKERL_SVECTOR_HAS_THREE_WAY_COMPARISON

namespace {

template <typename T>
using ordering_of = std::compare_three_way_result_t<ankerl::svector<T, 3>>;

static_assert(std::is_same_v<ordering_of<std::unique_ptr<int>>, std::strong_ordering>);
static_assert(std::is_same_v<ordering_of<ankerl::svector<double, 2>>, std::partial_ordering>);

// No order for the element, no order for the container. It can still be compared for equality.
struct EqualityOnly {
    int value;

    friend auto operator==(EqualityOnly const&, EqualityOnly const&) -> bool = default;
};
static_assert(std::equality_comparable<ankerl::svector<EqualityOnly, 3>>);
static_assert(!std::three_way_comparable<ankerl::svector<EqualityOnly, 3>>);
static_assert(!std::totally_ordered<ankerl::svector<EqualityOnly, 3>>);

struct Version {
    ankerl::svector<int, 3> parts;
    std::string suffix;

    friend auto operator<=>(Version const&, Version const&) = default;
};

} // namespace

TEST_CASE("equality_without_an_order") {
    auto const a = ankerl::svector<EqualityOnly, 3>{EqualityOnly{1}, EqualityOnly{2}};
    auto const b = ankerl::svector<EqualityOnly, 7>{EqualityOnly{1}, EqualityOnly{3}};
    REQUIRE(a == a);
    REQUIRE(a != b);
}

TEST_CASE("three_way_unordered") {
    auto const nan = std::numeric_limits<double>::quiet_NaN();
    auto const a = ankerl::svector<double, 3>{1.0, nan};
    auto const b = ankerl::svector<double, 7>{1.0, 2.0};
    REQUIRE(((a <=> b) == std::partial_ordering::unordered));
    REQUIRE(!(a <= b));
    REQUIRE(!(a >= b));

    // decided before it gets to the NaN
    auto const c = ankerl::svector<double, 3>{0.0, nan};
    REQUIRE(c <= b);
}

TEST_CASE("three_way_defaulted_in_a_class_with_an_svector") {
    auto const a = Version{{1, 4, 0}, "b"};
    auto const b = Version{{1, 4, 0, 1}, "a"};
    REQUIRE(a < b);
    REQUIRE(b >= a);
    REQUIRE(a != b);
    REQUIRE(a == Version{{1, 4, 0}, "b"});
    REQUIRE(a > Version{{1, 4, 0}, "a"});
}

#endif
