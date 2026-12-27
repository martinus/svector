// Tests for https://github.com/martinus/svector/issues/103
//
// Going from the heap back to the inline storage builds elements on top of the bytes that hold the
// pointer whenever alignof(T) < sizeof(void*). When a move constructor throws in the middle of that,
// the container is still indirect, so the pointer has to be what it was. These try every point at
// which a relocation can throw, for every alignment that overlaps and one that does not.
//
// Run under asan, the failures here are wild pointers and leaks rather than wrong values.

#include <ankerl/svector.h>

#include <doctest.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

// Every copy and every move spends one, and the one that finds nothing left throws.
int budget = 0;    // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
int num_alive = 0; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
constexpr auto unlimited = 1000000;

void tick() {
    if (--budget < 0) {
        throw std::runtime_error("relocation");
    }
}

template <typename Int>
struct Throwing {
    Int value;

    explicit Throwing(int v)
        : value(static_cast<Int>(v)) {
        ++num_alive;
    }
    Throwing(Throwing const& other)
        : value(other.value) {
        tick();
        ++num_alive;
    }
    Throwing(Throwing&& other) // NOLINT(performance-noexcept-move-constructor)
        : value(other.value) {
        tick();
        ++num_alive;
    }
    auto operator=(Throwing const&) -> Throwing& = default;
    auto operator=(Throwing&&) -> Throwing& = default; // NOLINT(performance-noexcept-move-constructor)
    ~Throwing() {
        --num_alive;
    }
};

template <typename Sv>
void fill(Sv& sv, size_t count) {
    budget = unlimited;
    for (size_t i = 0; i < count; ++i) {
        sv.emplace_back(static_cast<int>(i) + 1);
    }
}

template <typename Sv>
void require_holds_1_to_n(Sv const& sv, size_t count) {
    REQUIRE(sv.size() == count);
    for (size_t i = 0; i < count; ++i) {
        REQUIRE(sv[i].value == static_cast<decltype(sv[i].value)>(i + 1));
    }
}

// Remembers which allocator each block came from.
std::map<void*, int> g_owner; // NOLINT

template <typename T>
struct PropagatingAllocator {
    using value_type = T;
    using propagate_on_container_swap = std::true_type;
    using propagate_on_container_move_assignment = std::true_type;
    using is_always_equal = std::false_type;

    int id;

    explicit PropagatingAllocator(int i)
        : id(i) {}
    template <typename U>
    PropagatingAllocator(
        PropagatingAllocator<U> const& other) // NOLINT(google-explicit-constructor,hicpp-explicit-conversions)
        : id(other.id) {}

    // Moving out of an allocator by assignment may change it, so nobody may rely on it afterwards.
    PropagatingAllocator(PropagatingAllocator const&) = default;
    PropagatingAllocator(PropagatingAllocator&&) noexcept = default;
    auto operator=(PropagatingAllocator const&) -> PropagatingAllocator& = default;
    auto operator=(PropagatingAllocator&& other) noexcept -> PropagatingAllocator& {
        id = std::exchange(other.id, -1);
        return *this;
    }
    ~PropagatingAllocator() = default;

    auto allocate(size_t n) -> T* {
        auto* const p = std::allocator<T>().allocate(n);
        g_owner[p] = id;
        return p;
    }
    void deallocate(T* p, size_t n) {
        // a CHECK, because this runs in a destructor
        CHECK(g_owner[p] == id);
        g_owner.erase(p);
        std::allocator<T>().deallocate(p, n);
    }

    template <typename U>
    auto operator==(PropagatingAllocator<U> const& other) const -> bool {
        return id == other.id;
    }
    template <typename U>
    auto operator!=(PropagatingAllocator<U> const& other) const -> bool {
        return id != other.id;
    }
};

} // namespace

TEST_CASE_TEMPLATE("throwing_move_in_swap_of_direct_and_indirect", Int, int8_t, int16_t, int32_t, int64_t) {
    using Sv = ankerl::svector<Throwing<Int>, 4>;
    for (int const num_ok : {0, 1, 2, 3}) {
        for (bool const indirect_first : {false, true}) {
            CAPTURE(num_ok);
            CAPTURE(indirect_first);
            {
                auto direct = Sv();
                auto indirect = Sv();
                fill(direct, 4);
                fill(indirect, 20);

                budget = num_ok;
                if (indirect_first) {
                    REQUIRE_THROWS_AS(indirect.swap(direct), std::runtime_error);
                } else {
                    REQUIRE_THROWS_AS(direct.swap(indirect), std::runtime_error);
                }
                budget = unlimited;

                require_holds_1_to_n(direct, 4);
                require_holds_1_to_n(indirect, 20);

                // both are still containers
                direct.swap(indirect);
                require_holds_1_to_n(direct, 20);
                require_holds_1_to_n(indirect, 4);
            }
            REQUIRE(num_alive == 0);
        }
    }
}

TEST_CASE_TEMPLATE("throwing_move_in_shrink_to_fit", Int, int8_t, int16_t, int32_t, int64_t) {
    for (int const num_ok : {0, 1, 2, 3}) {
        CAPTURE(num_ok);
        {
            auto sv = ankerl::svector<Throwing<Int>, 4>();
            fill(sv, 20);
            sv.erase(sv.begin() + 4, sv.end());

            budget = num_ok;
            REQUIRE_THROWS_AS(sv.shrink_to_fit(), std::runtime_error);
            budget = unlimited;
            require_holds_1_to_n(sv, 4);

            sv.shrink_to_fit();
            require_holds_1_to_n(sv, 4);
        }
        REQUIRE(num_alive == 0);
    }
}

TEST_CASE("throwing_copy_in_copy_constructor_does_not_leak") {
    using Sv = ankerl::svector<Throwing<int>, 2>;
    {
        auto sv = Sv();
        fill(sv, 20);
        for (int const num_ok : {0, 1, 19}) {
            budget = num_ok;
            REQUIRE_THROWS_AS(static_cast<void>(Sv(sv)), std::runtime_error);
        }
        budget = unlimited;
        require_holds_1_to_n(Sv(sv), 20);
    }
    REQUIRE(num_alive == 0);
}

TEST_CASE("throwing_move_in_swap_keeps_allocations_with_their_allocator") {
    using T = Throwing<int64_t>;
    using Alloc = PropagatingAllocator<T>;
    {
        auto direct = ankerl::svector<T, 2, Alloc>(Alloc(1));
        auto indirect = ankerl::svector<T, 2, Alloc>(Alloc(2));
        fill(direct, 2);
        fill(indirect, 20);

        budget = 1;
        REQUIRE_THROWS_AS(direct.swap(indirect), std::runtime_error);
        budget = unlimited;
        REQUIRE(direct.get_allocator().id == 1);
        REQUIRE(indirect.get_allocator().id == 2);

        direct.swap(indirect);
        REQUIRE(direct.get_allocator().id == 2);
        REQUIRE(indirect.get_allocator().id == 1);
        require_holds_1_to_n(direct, 20);
        require_holds_1_to_n(indirect, 2);
    }
    REQUIRE(num_alive == 0);
    REQUIRE(g_owner.empty());
}

namespace {

// Remembers which allocator built the element at an address.
std::map<void const*, int> g_builder; // NOLINT

template <typename T>
struct BuildingAllocator : PropagatingAllocator<T> {
    using PropagatingAllocator<T>::PropagatingAllocator;

    template <typename U>
    struct rebind {
        using other = BuildingAllocator<U>;
    };

    template <typename U>
    BuildingAllocator(BuildingAllocator<U> const& other) // NOLINT(google-explicit-constructor,hicpp-explicit-conversions)
        : PropagatingAllocator<T>(other.id) {}

    template <typename... Args>
    void construct(T* p, Args&&... args) {
        ::new (static_cast<void*>(p)) T(std::forward<Args>(args)...);
        g_builder[p] = this->id;
    }

    void destroy(T* p) {
        CHECK(g_builder[p] == this->id);
        g_builder.erase(p);
        p->~T();
    }
};

} // namespace

// When the allocators trade places, an element has to end up in memory that its new allocator built.
TEST_CASE("swap_with_allocators_that_build_their_elements") {
    using T = Throwing<int>;
    using Alloc = BuildingAllocator<T>;
    using Sv = ankerl::svector<T, 3, Alloc>;
    for (size_t const size_a : {size_t{0}, size_t{1}, size_t{3}, size_t{20}}) {
        for (size_t const size_b : {size_t{0}, size_t{2}, size_t{3}, size_t{20}}) {
            CAPTURE(size_a);
            CAPTURE(size_b);
            {
                auto a = Sv(Alloc(1));
                auto b = Sv(Alloc(2));
                fill(a, size_a);
                fill(b, size_b);
                a.swap(b);
                require_holds_1_to_n(a, size_b);
                require_holds_1_to_n(b, size_a);
                REQUIRE(a.get_allocator().id == 2);
            }
            REQUIRE(num_alive == 0);
            REQUIRE(g_builder.empty());
            REQUIRE(g_owner.empty());
        }
    }
}

// The same when one of the moves throws. What is left where is up to swap(), but whatever is left has to
// be with the allocator that built it, which BuildingAllocator and PropagatingAllocator check.
TEST_CASE("throwing_move_in_swap_with_allocators_that_build_their_elements") {
    using T = Throwing<int>;
    using Alloc = BuildingAllocator<T>;
    using Sv = ankerl::svector<T, 3, Alloc>;
    for (size_t const size_a : {size_t{0}, size_t{2}, size_t{3}, size_t{20}}) {
        for (size_t const size_b : {size_t{0}, size_t{2}, size_t{3}, size_t{20}}) {
            for (int num_ok = 0; num_ok < 9; ++num_ok) {
                CAPTURE(size_a);
                CAPTURE(size_b);
                CAPTURE(num_ok);
                {
                    auto a = Sv(Alloc(1));
                    auto b = Sv(Alloc(2));
                    fill(a, size_a);
                    fill(b, size_b);
                    budget = num_ok;
                    try {
                        a.swap(b);
                    } catch (std::runtime_error const&) {
                        // fine
                    }
                    budget = unlimited;
                    REQUIRE(static_cast<size_t>(num_alive) == a.size() + b.size());
                    a.emplace_back(1);
                    b.emplace_back(1);
                }
                REQUIRE(num_alive == 0);
                REQUIRE(g_builder.empty());
                REQUIRE(g_owner.empty());
            }
        }
    }
}

TEST_CASE("throwing_move_in_move_assignment_keeps_elements_with_their_allocator") {
    using T = Throwing<int>;
    using Alloc = BuildingAllocator<T>;
    using Sv = ankerl::svector<T, 3, Alloc>;
    for (size_t const size_a : {size_t{0}, size_t{2}, size_t{3}, size_t{20}}) {
        for (size_t const size_b : {size_t{0}, size_t{2}, size_t{3}, size_t{20}}) {
            for (int num_ok = 0; num_ok < 9; ++num_ok) {
                CAPTURE(size_a);
                CAPTURE(size_b);
                CAPTURE(num_ok);
                {
                    auto a = Sv(Alloc(1));
                    auto b = Sv(Alloc(2));
                    fill(a, size_a);
                    fill(b, size_b);
                    budget = num_ok;
                    try {
                        a = std::move(b);
                        REQUIRE(a.size() == size_b);
                        REQUIRE(a.get_allocator().id == 2);
                    } catch (std::runtime_error const&) {
                        REQUIRE(static_cast<size_t>(num_alive) == a.size() + b.size()); // NOLINT(bugprone-use-after-move)
                    }
                    budget = unlimited;
                }
                REQUIRE(num_alive == 0);
                REQUIRE(g_builder.empty());
                REQUIRE(g_owner.empty());
            }
        }
    }
}
