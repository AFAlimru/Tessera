// 离线断言：烘焙单元缓存的读写、版本隔离、图片缺失、文件戳和淘汰规则。
#include "game/BakeStore.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
using namespace tessera::game::javapacks::cache;
using tessera::java::BakeUnit;

namespace {

int failures = 0;

void check(bool ok, char const* what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

uint64_t goodHash(char, std::string const&) { return 0x1111; }
uint64_t otherHash(char, std::string const&) { return 0x2222; }

BakeUnit makeUnit(std::string context, std::string texture = {}) {
    BakeUnit unit;
    unit.inputs.push_back({'r', "key"});
    unit.context = std::move(context);
    unit.rules   = "{}";
    unit.rules_n = 1;
    if (!texture.empty()) unit.textures.push_back(std::move(texture));
    return unit;
}

void writeFile(fs::path const& file, std::string const& bytes) {
    std::ofstream(file, std::ios::binary | std::ios::trunc) << bytes;
}

std::string readFile(fs::path const& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void basicRoundTrip(fs::path const& root) {
    Store store;
    store.begin(root, "v1");
    check(store.enabled(), "enabled after begin");
    store.keep("stone", makeUnit("", "t1"), goodHash);
    Pngs pngs{{"t1", "PNGDATA"}};
    check(store.appendImages(pngs), "append image");
    check(store.appendImages(pngs), "append existing image is a no-op");
    check(store.reuse("stone", "", goodHash) != nullptr, "reuse after keep");
    check(store.reuse("stone", "@items", goodHash) == nullptr, "context must match");
    check(store.reuse("stone", "", otherHash) == nullptr, "changed input must miss");
    check(store.reuse("dirt", "", goodHash) == nullptr, "unknown unit must miss");
    std::ifstream images;
    check(store.readImage("t1", images) == std::optional<std::string>{"PNGDATA"}, "read appended image");
    auto const saved = store.save(1ull << 20);
    check(saved.unitsSaved && saved.stampsSaved, "save succeeds");

    auto const unitsBefore = readFile(root / "units.bin");
    auto const stampsBefore = readFile(root / "stamps.bin");
    {
        Store warm;
        warm.begin(root, "v1");
        check(warm.reuse("stone", "", goodHash) != nullptr, "reuse in warm store");
        auto const skipped = warm.save(1ull << 20);
        check(skipped.unitsSaved && skipped.stampsSaved, "warm save succeeds");
        check(readFile(root / "units.bin") == unitsBefore, "warm save keeps units.bin");
        check(readFile(root / "stamps.bin") == stampsBefore, "warm save keeps stamps.bin");
    }

    Store reloaded;
    reloaded.begin(root, "v1");
    check(reloaded.reuse("stone", "", goodHash) != nullptr, "reuse after reopen");
    std::ifstream again;
    check(reloaded.readImage("t1", again) == std::optional<std::string>{"PNGDATA"}, "image after reopen");

    reloaded.rememberStamp(77, 999);
    reloaded.save(1ull << 20);
    Store stamps;
    stamps.begin(root, "v1");
    check(stamps.lookupStamp(77) == std::optional<uint64_t>{999}, "stamp survives reopen");
    check(!stamps.lookupStamp(78), "unknown stamp misses");
}

void versionIsolation(fs::path const& root) {
    Store store;
    store.begin(root, "v1");
    store.keep("stone", makeUnit("", "t1"), goodHash);
    store.appendImages({{"t1", "PNGDATA"}});
    store.save(1ull << 20);

    store.begin(root, "v2");
    check(store.reuse("stone", "", goodHash) == nullptr, "other baker version misses");
    std::ifstream other;
    check(!store.readImage("t1", other), "other baker version has no image index");

    store.begin(root, "v1");
    check(store.reuse("stone", "", goodHash) != nullptr, "return to earlier version reuses");
    std::ifstream images;
    check(store.readImage("t1", images) == std::optional<std::string>{"PNGDATA"}, "return to earlier version keeps image");
}

void damagedFiles(fs::path const& root) {
    Store store;
    store.begin(root, "v1");
    store.keep("stone", makeUnit("", "t1"), goodHash);
    store.appendImages({{"t1", "PNGDATA"}});
    store.save(1ull << 20);

    writeFile(root / "units.bin", "not a store");
    Store damaged;
    damaged.begin(root, "v1");
    check(damaged.reuse("stone", "", goodHash) == nullptr, "damaged units are ignored");

    Store missingImage;
    fs::remove(root / "units.bin");
    fs::remove(root / "stamps.bin");
    fs::remove(root / "images.bin");
    missingImage.begin(root, "v1");
    missingImage.keep("stone", makeUnit("", "t1"), goodHash);
    missingImage.save(1ull << 20);
    fs::remove(root / "images.bin");
    Store reopened;
    reopened.begin(root, "v1");
    check(reopened.reuse("stone", "", goodHash) == nullptr, "unit needing a missing image is not reused");
    std::ifstream images;
    check(!reopened.readImage("t1", images), "missing image reads as null");
}

void eviction(fs::path const& root) {
    Store store;
    store.begin(root, "v1");
    store.keep("old", makeUnit(""), goodHash);
    store.save(1ull << 20);
    store.begin(root, "v1");
    store.keep("new", makeUnit(""), goodHash);
    auto const saved = store.save(0);
    check(saved.droppedUnits == 1, "cap drops the earlier unit only");
    check(saved.compacted, "no image compaction needed");
    Store reopened;
    reopened.begin(root, "v1");
    check(reopened.reuse("old", "", goodHash) == nullptr, "earlier unit evicted");
    check(reopened.reuse("new", "", goodHash) != nullptr, "current unit kept");
}

void javaVersions(fs::path const& root) {
    auto const bake = [&](std::string const& version) {
        Store store;
        store.begin(directoryFor(root, version), version);
        bool const reused = store.reuse("stone", "", goodHash) != nullptr;
        if (!reused) store.keep("stone", makeUnit("", "t1"), goodHash), store.appendImages({{"t1", "PNG " + version}});
        store.save(1ull << 20);
        return reused;
    };
    check(!bake("1.21.11") && !bake("1.20.1"), "each Java version starts empty");
    check(bake("1.21.11") && bake("1.20.1"), "going back to a Java version reuses its units");
    auto const now = fs::file_time_type::clock::now();
    fs::last_write_time(root / "1.21.11" / "units.bin", now - std::chrono::hours(2));
    fs::last_write_time(root / "1.20.1" / "units.bin", now - std::chrono::hours(1));
    check(!bake("1.19.4") && !bake("1.18.2"), "more versions");
    check(!fs::exists(root / "1.21.11") && fs::exists(root / "1.20.1") && fs::exists(root / "1.19.4"), "only the latest three are kept");
    check(directoryFor({}, "1.21.11").empty() && directoryFor(root, "").empty(), "no store without a folder or a version");

    Store store;
    store.begin(directoryFor(root, "1.18.2"), "1.18.2");
    check(store.reuse("stone", "", goodHash) != nullptr, "units are there before release");
    store.release();
    check(!store.enabled() && !store.reuse("stone", "", goodHash), "release empties the store");
    store.begin(directoryFor(root, "1.18.2"), "1.18.2");
    std::ifstream images;
    check(store.reuse("stone", "", goodHash) != nullptr && store.readImage("t1", images) == std::optional<std::string>{"PNG 1.18.2"},
          "begin after release reads the files again");
    store.keep("dirt", makeUnit(""), goodHash);
    store.release();
    check(store.reuse("dirt", "", goodHash) != nullptr, "release keeps what is not saved yet");
}

} // namespace

int main(int argc, char** argv) {
    fs::path const root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "tessera-bake-store-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    check(!ec, "test directory");
    basicRoundTrip(root / "basic");
    versionIsolation(root / "version");
    javaVersions(root / "java");
    damagedFiles(root / "damaged");
    eviction(root / "eviction");
    if (!failures) fs::remove_all(root, ec);
    if (failures) {
        std::cerr << "FAIL: " << failures << " check(s)\n";
        return 1;
    }
    std::cout << "PASS: bake store round trip, version isolation, damage, stamps and eviction\n";
    return 0;
}
