#include <ankerl/svector.h>

#include <app/Counter.h>

#include <doctest.h>

#include <cstddef>
#include <memory>
#include <utility>

namespace {

struct Node {
    int value = 0;
    ankerl::svector<std::unique_ptr<Node>, 3> children{};
};

auto make_nodes(size_t count) -> ankerl::svector<std::unique_ptr<Node>, 3> {
    auto nodes = ankerl::svector<std::unique_ptr<Node>, 3>();
    for (size_t i = 0; i < count; ++i) {
        nodes.push_back(std::make_unique<Node>());
        nodes.back()->value = static_cast<int>(i);
    }
    return nodes;
}

} // namespace

TEST_CASE("copy_assignment") {
    auto counts = Counter();
    INFO(counts);
    auto sv = ankerl::svector<Counter::Obj, 3>();
    sv.emplace_back(1, counts);
    sv.emplace_back(2, counts);

    auto sv2 = ankerl::svector<Counter::Obj, 3>();
    sv2.emplace_back(3, counts);

    REQUIRE(counts.copyCtor == 0);
    REQUIRE(counts.dtor == 0);
    counts("created both");
    sv2 = sv;
    counts("after sv2 = sv");

    REQUIRE(sv.size() == 2);
    REQUIRE(sv[0].get() == 1);
    REQUIRE(sv[1].get() == 2);

    REQUIRE(sv2.size() == 2);
    REQUIRE(sv2[0].get() == 1);
    REQUIRE(sv2[1].get() == 2);

    REQUIRE(counts.dtor == 1);
    REQUIRE(counts.copyCtor == 2);
}

TEST_CASE("copy_assignment_self") {
    auto counts = Counter();
    INFO(counts);
    auto sv = ankerl::svector<Counter::Obj, 3>();
    sv.emplace_back(1, counts);
    sv.emplace_back(2, counts);

    // selfassignment
    counts("before selfassignment");
    auto& sv2 = sv;
    sv2 = sv;
    counts("after selfassignment");

    REQUIRE(counts.copyCtor == 0);
    REQUIRE(counts.dtor == 0);
}

TEST_CASE("move_assignment") {
    auto counts = Counter();
    INFO(counts);
    auto a = ankerl::svector<Counter::Obj, 3>();
    a.emplace_back(1, counts);
    a.emplace_back(2, counts);

    auto b = ankerl::svector<Counter::Obj, 3>();
    b.emplace_back(3, counts);
    b.emplace_back(4, counts);
    b.emplace_back(5, counts);

    REQUIRE(counts.moveAssign == 0);
    REQUIRE(counts.dtor == 0);
    counts("before move");
    a = std::move(b);
    counts("after move");
    // b's 3 elements move out of b before a's own 2 go, because b might be owned by one of those, see
    // move_assignment_from_something_we_own.
    REQUIRE(counts.moveCtor == 3 + 3);
    REQUIRE(counts.dtor == 3 + 2 + 3);

    // additionally set moved-from to be clear
    REQUIRE(b.empty()); // NOLINT(hicpp-invalid-access-moved)
    REQUIRE(a.size() == 3);
    REQUIRE(a[0].get() == 3);
    REQUIRE(a[1].get() == 4);
    REQUIRE(a[2].get() == 5);

    auto total_before = counts.total();
    auto* ptr = &a;
    *ptr = std::move(a);
    auto total_after = counts.total();
    REQUIRE(total_after == total_before);
}

TEST_CASE("move_assignment_largeboth") {
    auto counts = Counter();
    INFO(counts);
    {
        auto a = ankerl::svector<Counter::Obj, 3>();
        auto b = ankerl::svector<Counter::Obj, 3>();
        for (size_t i = 0; i < 100; ++i) {
            a.emplace_back(i, counts);
            b.emplace_back(1000 + i, counts);
        }

        auto const* ptr = b.data();

        counts("after_creation");
        auto dtor_before = counts.dtor;
        a = std::move(b);
        counts("after_creation");
        REQUIRE(a.size() == 100);
        REQUIRE(counts.dtor == dtor_before + 100);
        for (size_t i = 0; i < 100; ++i) {
            REQUIRE(a[i].get() == 1000 + i);
        }

        auto c = ankerl::svector<Counter::Obj, 3>();
        counts("before emplace_back");
        c.emplace_back(9999999, counts);
        counts("after emplace_back");

        c = std::move(a);
        counts("after c = std::move(a)");
        REQUIRE(a.empty()); // NOLINT(hicpp-invalid-access-moved)
        REQUIRE(c.size() == 100);
        for (size_t i = 0; i < 100; ++i) {
            REQUIRE(c[i].get() == 1000 + i);
        }

        // make sure its' actually the same memory
        REQUIRE(c.data() == ptr);
        counts("before dtor all");
    }
    counts("finished");
    REQUIRE(counts.ctor == 201);
    REQUIRE(counts.ctor + counts.moveCtor == counts.dtor);
}

TEST_CASE("assign_initializerlist") {
    auto counts = Counter();
    INFO(counts);

    auto a = ankerl::svector<Counter::Obj, 3>();
    a.emplace_back(123, counts);
    counts("after emplace");
    a = std::initializer_list<Counter::Obj>{{1, counts}, {2, counts}, {3, counts}};
    counts("after assignment with initializer_list");
    REQUIRE(counts.dtor == 1 + 3);
    REQUIRE(counts.copyCtor == 3); // can't move from initializer_list :-(
}

// What is moved from may be owned by one of the elements that the assignment gets rid of. Replacing a
// list of nodes by the children of one of them is the usual way to get there, and it works with
// std::vector. Destroying our elements first is a use after free, which only asan shows reliably.
TEST_CASE("move_assignment_from_something_we_own") {
    for (size_t const num_nodes : {size_t{1}, size_t{3}, size_t{20}}) {
        for (size_t const num_children : {size_t{0}, size_t{2}, size_t{3}, size_t{20}}) {
            CAPTURE(num_nodes);
            CAPTURE(num_children);
            auto nodes = make_nodes(num_nodes);
            nodes[0]->children = make_nodes(num_children);

            nodes = std::move(nodes[0]->children);

            REQUIRE(nodes.size() == num_children);
            for (size_t i = 0; i < num_children; ++i) {
                REQUIRE(nodes[i]->value == static_cast<int>(i));
            }
        }
    }
}

// The same with an element whose move does not carry the contents along, because it is a copy.
TEST_CASE("move_assignment_from_something_we_own_with_copying_moves") {
    struct Deep {
        int value;
        std::unique_ptr<ankerl::svector<Deep, 2>> children;

        explicit Deep(int v)
            : value(v)
            , children(std::make_unique<ankerl::svector<Deep, 2>>()) {}
        Deep(Deep const& other)
            : value(other.value)
            , children(std::make_unique<ankerl::svector<Deep, 2>>(*other.children)) {}
        auto operator=(Deep const& other) -> Deep& {
            if (this != &other) {
                value = other.value;
                children = std::make_unique<ankerl::svector<Deep, 2>>(*other.children);
            }
            return *this;
        }
        ~Deep() = default;
    };

    for (int const num_nodes : {1, 2, 10}) {
        for (int const num_children : {0, 1, 2, 10}) {
            auto nodes = ankerl::svector<Deep, 2>();
            for (int i = 0; i < num_nodes; ++i) {
                nodes.emplace_back(-1);
            }
            for (int i = 0; i < num_children; ++i) {
                nodes[0].children->emplace_back(i);
            }

            nodes = std::move(*nodes[0].children);

            REQUIRE(nodes.size() == static_cast<size_t>(num_children));
            for (int i = 0; i < num_children; ++i) {
                REQUIRE(nodes[static_cast<size_t>(i)].value == i);
            }
        }
    }
}
