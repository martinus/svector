// Runs random operations on a handful of svectors and on a std::vector<int> for each, with copies and
// moves of the elements that throw every now and then.
//
// The fuzz test compares against std::vector too, but never lets anything throw, never swaps and never
// has more than one svector. That combination is where issue #103 was.

#include <ankerl/svector.h>

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
int countdown = -1; // the operation that brings this to 0 throws, negative never does
std::unordered_set<void const*> alive;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

void tick() {
    if (countdown > 0 && --countdown == 0) {
        countdown = -1;
        throw std::runtime_error("tick");
    }
}

// Knows whether it exists. Int decides the alignment, and with it whether inline elements overlap the
// pointer.
template <typename Int>
class Tracked {
    Int m_value;

    void born() {
        if (!alive.insert(this).second) {
            FAIL("constructed on top of a living element");
        }
    }

    void require_alive() const {
        if (alive.count(this) == 0) {
            FAIL("used an element that does not exist");
        }
    }

public:
    Tracked()
        : m_value(0) {
        tick();
        born();
    }
    explicit Tracked(int v)
        : m_value(static_cast<Int>(v)) {
        tick();
        born();
    }
    Tracked(Tracked const& other)
        : m_value(other.m_value) {
        other.require_alive();
        tick();
        born();
    }
    Tracked(Tracked&& other) // NOLINT(performance-noexcept-move-constructor)
        : m_value(other.m_value) {
        other.require_alive();
        tick();
        born();
        other.m_value = -1;
    }
    auto operator=(Tracked const& other) -> Tracked& { // NOLINT(cert-oop54-cpp)
        require_alive();
        other.require_alive();
        tick();
        m_value = other.m_value;
        return *this;
    }
    auto operator=(Tracked&& other) -> Tracked& { // NOLINT(performance-noexcept-move-constructor)
        require_alive();
        other.require_alive();
        tick();
        if (this != &other) {
            m_value = other.m_value;
            other.m_value = -1;
        }
        return *this;
    }
    ~Tracked() {
        CHECK(alive.erase(this) == 1);
    }

    [[nodiscard]] auto get() const -> int {
        require_alive();
        return static_cast<int>(m_value);
    }
};

template <typename Sv>
auto contents(Sv const& sv) -> std::vector<int> {
    auto v = std::vector<int>();
    for (auto const& e : sv) {
        v.push_back(e.get());
    }
    return v;
}

template <typename T, size_t N>
void run(uint32_t seed, size_t num_operations) {
    using Sv = ankerl::svector<T, N>;
    using Model = std::vector<int>;

    auto rng = std::mt19937(seed);
    auto below = [&](size_t n) {
        return static_cast<size_t>(rng() % n);
    };

    auto svs = std::array<Sv, 3>();
    auto models = std::array<Model, 3>();
    // big enough to get out of the inline storage, small enough to come back often
    auto const max_size = 2 * svs[0].capacity() + 3;

    for (size_t op = 0; op < num_operations; ++op) {
        auto const ia = below(3);
        auto const ib = (ia + 1 + below(2)) % 3; // always a different one
        auto& a = svs[ia];
        auto& b = svs[ib];
        auto& model_a = models[ia];
        auto& model_b = models[ib];
        auto const pos = below(model_a.size() + 1);
        auto const it = static_cast<std::ptrdiff_t>(pos);
        auto const count = below(max_size);
        auto const value = static_cast<int>(below(100));
        auto const what = below(20);

        auto const elements = std::vector<T>(count % 6, T(value)); // for insert() and assign()
        countdown = below(4) == 0 ? static_cast<int>(1 + below(max_size)) : -1;
        auto threw = false;
        try {
            switch (what) {
            case 0:
            case 1:
            case 2:
                a.emplace_back(value);
                model_a.push_back(value);
                break;
            case 3:
                if (!model_a.empty()) {
                    a.pop_back();
                    model_a.pop_back();
                }
                break;
            case 4:
                a.emplace(a.begin() + it, value);
                model_a.insert(model_a.begin() + it, value);
                break;
            case 5:
                a.insert(a.begin() + it, count % 6, T(value));
                model_a.insert(model_a.begin() + it, count % 6, value);
                break;
            case 6:
                a.insert(a.begin() + it, elements.begin(), elements.end());
                model_a.insert(model_a.begin() + it, count % 6, value);
                break;
            case 7:
                if (!model_a.empty()) {
                    a.push_back(a[pos % a.size()]);
                    model_a.push_back(int(model_a[pos % model_a.size()]));
                }
                break;
            case 8:
                a.erase(a.begin() + it, a.end());
                model_a.erase(model_a.begin() + it, model_a.end());
                break;
            case 9:
                if (pos != model_a.size()) {
                    a.erase(a.begin() + it);
                    model_a.erase(model_a.begin() + it);
                }
                break;
            case 10:
                a.resize(count);
                model_a.resize(count);
                break;
            case 11:
                a.resize(count, T(value));
                model_a.resize(count, value);
                break;
            case 12:
                a.assign(count, T(value));
                model_a.assign(count, value);
                break;
            case 13:
                a = b;
                model_a = model_b;
                break;
            case 14:
                a = std::move(b);
                model_a = std::exchange(model_b, {});
                break;
            case 15:
                a.reserve(count);
                break;
            case 16:
                a.shrink_to_fit();
                break;
            case 17: {
                auto copy = a;
                copy.swap(b);
                model_b = model_a;
                break;
            }
            default:
                a.swap(b);
                model_a.swap(model_b);
                break;
            }
        } catch (std::runtime_error const&) {
            threw = true;
        }
        countdown = -1;

        CAPTURE(seed);
        CAPTURE(op);
        CAPTURE(what);
        if (threw) {
            // no promise about the values, only that these are containers with elements in them
            for (size_t i = 0; i < svs.size(); ++i) {
                models[i] = contents(svs[i]);
            }
        }
        auto num_elements = elements.size();
        for (size_t i = 0; i < svs.size(); ++i) {
            REQUIRE(contents(svs[i]) == models[i]);
            REQUIRE(svs[i].size() <= svs[i].capacity());
            num_elements += models[i].size();
        }
        REQUIRE(alive.size() == num_elements); // none leaked, none counted that does not exist
    }
}

} // namespace

TEST_CASE_TEMPLATE("random_model", Int, int8_t, int16_t, int32_t, int64_t) {
    for (uint32_t seed = 0; seed < 25; ++seed) {
        run<Tracked<Int>, 0>(seed, 200);
        run<Tracked<Int>, 1>(seed, 200);
        run<Tracked<Int>, 5>(seed, 200);
        run<Tracked<Int>, 20>(seed, 200);
        REQUIRE(alive.empty());
    }
}
