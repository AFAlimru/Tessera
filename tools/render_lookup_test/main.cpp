// 与改动前的顺序扫描逐项比较。这里只计 CPU 规则查询，不模拟图集、绘制或游戏帧时间。
#include "game/CitIndex.h"
#include "game/CtmTileIndex.h"
#include "game/RenderSnapshot.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <thread>

namespace {
using namespace tessera;
using game::ctm::TileIndex;
using game::items::CitIndex;
using Sources = std::vector<std::vector<UvRect>>;
using Hits = std::vector<std::pair<std::size_t, UvRect>>;
using Clock = std::chrono::steady_clock;

void require(bool ok, char const* msg) {
    if (!ok) throw std::runtime_error(msg);
}

template <class F>
void linear(Sources const& input, float u, float v, F&& visit) {
    for (std::size_t i = 0; i < input.size(); ++i) {
        for (auto const& rect : input[i]) {
            if (!rect.contains(u, v)) continue;
            visit(i, rect);
            break;
        }
    }
}

TileIndex build(Sources const& sources) {
    TileIndex index;
    for (std::size_t i = 0; i < sources.size(); ++i) index.add(i, sources[i]);
    return index;
}

Sources atlas(unsigned side) {
    Sources out;
    for (unsigned y = 0; y < side; ++y) {
        for (unsigned x = 0; x < side; ++x) {
            out.push_back({{float(x) / side, float(y) / side, float(x + 1) / side, float(y + 1) / side}});
        }
    }
    return out;
}

void checkTiles(Sources const& sources) {
    auto const index = build(sources);
    auto const check = [&](float u, float v) {
        Hits expected, actual;
        linear(sources, u, v, [&](auto i, auto const& r) { expected.emplace_back(i, r); });
        index.visit(u, v, [&](auto i, auto const& r) { actual.emplace_back(i, r); });
        require(expected == actual, "CTM 候选顺序、去重或首个源矩形不一致");
    };
    // 覆盖格子边线两侧和包含测试的容差极限，不只检查纹理中心。
    constexpr float e = UvRect::kTolerance;
    constexpr int divisions = 64;
    for (int i = 0; i <= divisions; ++i) {
        for (int j = 0; j <= divisions; ++j) {
            float const u = float(i) / divisions, v = float(j) / divisions;
            for (float delta : {-2 * e, -e, 0.f, e, 2 * e}) check(u + delta, v - delta);
        }
    }
    check(-0.3f, 1.1f);
    check(std::numeric_limits<float>::quiet_NaN(), 0.5f);
    check(0.5f, std::numeric_limits<float>::infinity());
}

void tileCases() {
    checkTiles({});
    checkTiles(atlas(2));
    auto input = atlas(16);
    UvRect const wide{0, 0, 1, 1};
    UvRect const local{0.45f, 0.45f, 0.54f, 0.54f};
    input[1] = {wide, local};
    input[3] = {local, local, wide};
    input[4].clear();
    input[5] = {{-0.5f, 0.8f, -0.1f, 1.2f}};
    input.back() = {wide};
    checkTiles(input);
}

cit::Rule rule(std::string name, std::string const& data) {
    std::string error;
    auto parsed = cit::parse(name, data, error);
    require(parsed.has_value(), "CIT 夹具解析失败");
    return std::move(*parsed);
}

void citCases() {
    std::vector<cit::Rule> rules{
        rule("first", "items=a b a\nweight=4\ndamage=3-5"),
        rule("second", "items=minecraft:a\nweight=4\nstackSize=2-"),
        rule("third", "items=b a\nweight=20\ncomponents.custom_name=ipattern:AB*"),
        rule("fourth", "items=b b\nenchantments=unbreaking\nweight=10"),
        rule("fifth", "items=c\nnbt.Potion=water"),
    };
    CitIndex index;
    for (auto const& r : rules) index.add(r, r.file);
    index.sortByWeight();
    std::stable_sort(rules.begin(), rules.end(), [](auto const& a, auto const& b) { return a.weight > b.weight; });
    cit::Facts facts;
    unsigned lookups = 0;
    facts.enchantLevel = [&](auto const&) { ++lookups; return 0; };
    facts.potion = [] { return "water"; };
    for (auto const* id : {"a", "b", "c", "other"}) {
        facts.id = id;
        for (auto const* name : {"ab123", "other"}) {
            facts.name = name;
            for (int damage = 0; damage <= 6; ++damage) {
                facts.damage = damage;
                facts.count = 3;
                auto it = std::ranges::find_if(rules, [&](auto const& r) { return cit::matches(r, facts); });
                lookups = 0;
                auto const* match = index.match(facts);
                require(it == rules.end() ? !match : match && it->file == *match, "CIT 顺序或条件不符");
                require(lookups <= 1, "一个物品 ID 重复执行同一规则");
            }
        }
    }
}

struct Generation {
    unsigned number;
    std::string name;
};
using Publisher = game::RenderSnapshot<Generation>;

void checkSnapshots() {
    Publisher source;
    Publisher::Reader main;
    require(!source.read(main), "初始快照不为空");
    source.publish(std::make_shared<Generation>(1, "1"));
    auto first = source.read(main);
    std::weak_ptr<Generation const> old = first;
    source.publish({});
    require(!source.read(main) && first && first->number == 1, "重入或空代使在途查询失效");
    first.reset();
    require(old.expired(), "线程缓存保活了旧资源");

    constexpr int workers = 4, rounds = 500;
    std::barrier gate(workers + 1);
    std::atomic<bool> ok{true};
    std::vector<std::jthread> readers;
    for (int i = 0; i < workers; ++i) {
        readers.emplace_back([&] {
            Publisher::Reader reader;
            for (unsigned n = 1; n <= rounds; ++n) {
                gate.arrive_and_wait();
                auto const pinned = source.read(reader);
                if (!pinned || pinned->number != n || pinned->name != std::to_string(n)) ok = false;
                gate.arrive_and_wait();
                // 下一次发布可能已开始，检查旧引用和新读取各自内部一致。
                auto const current = source.read(reader);
                if (!pinned || pinned->number != n || !current || current->name != std::to_string(current->number)) ok = false;
            }
        });
    }
    for (unsigned n = 1; n <= rounds; ++n) {
        source.publish(std::make_shared<Generation>(n, std::to_string(n)));
        gate.arrive_and_wait();
        gate.arrive_and_wait();
    }
    readers.clear();
    require(ok, "并发快照不一致");
}

template <class Before, class After>
void compare(char const* label, std::size_t count, Before&& before, After&& after) {
    constexpr std::size_t rounds = 7;
    std::array<double, rounds> oldTimes{}, newTimes{};
    auto measure = [&](auto& fn, double& elapsed) {
        auto const start = Clock::now();
        std::size_t checksum = 0;
        for (std::size_t i = 0; i < count; ++i) checksum += fn(i);
        elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        return checksum;
    };
    std::size_t sum{};
    for (std::size_t n = 0; n < rounds; ++n) {
        if (n % 2) {
            sum = measure(after, newTimes[n]);
            require(sum == measure(before, oldTimes[n]), "反向对照校验和不符");
        } else {
            sum = measure(before, oldTimes[n]);
            require(sum == measure(after, newTimes[n]), "正向对照校验和不符");
        }
    }
    std::ranges::sort(oldTimes);
    std::ranges::sort(newTimes);
    std::clog << label << " count=" << count << " rounds=" << rounds << " checksum=" << sum
              << " before_median_ms=" << oldTimes[rounds / 2] << " after_median_ms=" << newTimes[rounds / 2] << '\n';
}

void benchTiles() {
    auto const input = atlas(32);
    auto const index = build(input);
    auto sample = [](auto const& run, std::size_t i) {
        std::size_t sum = 0;
        float const u = (float(i % 64) + 0.5f) / 64.f, v = (float(i / 64 % 64) + 0.5f) / 64.f;
        run(u, v, [&](std::size_t rule, UvRect const&) { sum += rule + 1; });
        return sum;
    };
    auto old = [&](float u, float v, auto&& visit) { linear(input, u, v, visit); };
    auto now = [&](float u, float v, auto&& visit) { index.visit(u, v, visit); };
    compare("CTM 1024 tiles", 32768, [&](auto i) { return sample(old, i); }, [&](auto i) { return sample(now, i); });
}

void benchItems() {
    CitIndex index;
    std::vector<cit::Rule> input;
    std::vector<cit::Facts> queries;
    constexpr std::size_t items = 128;
    for (std::size_t i = 0; i < items; ++i) {
        cit::Facts facts;
        facts.id = "item_" + std::to_string(i);
        facts.damage = 7;
        queries.push_back(facts);
        for (long d = 0; d < 8; ++d) {
            cit::Rule r;
            r.items.push_back(facts.id);
            r.damage.push_back({d, d});
            r.file = "sprite_" + std::to_string(input.size());
            index.add(r, r.file);
            input.push_back(std::move(r));
        }
    }
    index.sortByWeight();
    compare("CIT 1024 rules", 16384, [&](auto i) {
        auto const& f = queries[i % items];
        for (auto const& r : input) if (cit::matches(r, f)) return std::hash<std::string>{}(r.file);
        return std::size_t{};
    }, [&](auto i) {
        auto const* value = index.match(queries[i % items]);
        return value ? std::hash<std::string>{}(*value) : std::size_t{};
    });
}
} // namespace

int main() {
    try {
        tileCases();
        citCases();
        checkSnapshots();
        benchTiles();
        benchItems();
        std::clog << "PASS: CTM ordered UV hits, CIT matching, concurrent snapshot replacement\n";
        return 0;
    } catch (std::exception const& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
