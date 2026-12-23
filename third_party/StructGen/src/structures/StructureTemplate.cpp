// 单件模板的**数据侧**实现（S2/S3）：族扫描 + 模板缓存 + 状态串表。
// 放置（挑选/旋转/写计划/读战利品表）在 StructureTemplatePlace.cpp —— 拆文件只为守住 400 行。
//
// 坐标系（与内置生成器一致，见 StructureBuilders.cpp 文件头）：
//   局部 (lx, ly, lz) 相对于锚点区块的世界坐标角，ly = 0 是**地基那一层**（结构坐在台基上）。
//   模板坐标 (tx, ty, tz) 是模板自己的盒子坐标（NbtTemplate::size），ty 向上。
//
// 挑选（确定性来源）：
//   变体 = hash(seed, 锚点区块, 族盐)，朝向 = 另一个盐的同族哈希。
//   两者都只依赖 (seed, 锚点, 描述符)，所以任何区块独立复算得到同一座结构 —— 这是
//   "邻块不复算错位"的前提（StructurePlanner.cpp 的 withinSpan 会再兜一层）。
#include "structures/StructureTemplateInternal.h"

#include "structures/Log.h"
#include "structures/Hash.h"
#include "structures/StructureTemplateMissing.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rupina::structures::detail {

namespace {

bool isAirState(std::string_view name) {
    return name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air" ||
           name == "air" || name.empty();
}

} // namespace

TemplateStore& store() {
    static thread_local TemplateStore s;
    return s;
}

void splitPrefix(std::string_view path, std::string_view& family, std::string_view& tail) {
    auto const cut = path.rfind('/');
    if (cut == std::string_view::npos || cut + 1 >= path.size()) {
        family = path;
        tail   = {};
        return;
    }
    family = path.substr(0, cut + 1);
    tail   = path.substr(cut + 1);
}

// 磁盘文件名（"igloo/top" → "igloo__top.bin"）；文件名的 "__" 是路径分隔的替身，
// 与 tools/nbt2pack.py 的写盘规则同源，两处必须一致。
std::string fileNameOf(std::string_view templatePath) {
    std::string out;
    out.reserve(templatePath.size() + 4);
    for (char const ch : templatePath) {
        if (ch == '/') out += kSepInFile;
        else out += ch;
    }
    out += ".bin";
    return out;
}

// 目录扫描：一次列出 packs/structures 下全部 .bin，按文件名前缀归族。失败只记录、不抛。
// 返回值交给 sharedIndex() **一次性发布**；整个进程里 buildIndex() 只会跑这一次
// （原来每个线程各跑一遍：21 个 worker → 21 遍扫描、21 行日志、21 份族表）。
SharedIndex buildIndex() {
    SharedIndex index;
    auto const  dir = structurePackDir();
    if (dir.empty()) {
        // 数据包缺失属于初始化失败：必须控制台可见 → 留 logInfo。
        logInfo("[struct] 模板目录缺失（packs/structures）→ 单件模板结构不生成（H4：保留其它结构）");
        return index;
    }
    index.packDir = dir.generic_string();
    std::error_code ec;
    std::vector<std::string> names;
    for (auto const& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string name = entry.path().filename().generic_string();
        if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".bin") != 0) continue;
        names.push_back(std::move(name));
    }
    if (ec) {
        logInfo("[struct] 模板目录读不出来（{}）→ 单件模板结构不生成", ec.message());
        return index;
    }
    std::sort(names.begin(), names.end());   // 遍历顺序确定（不依赖文件系统返回顺序）
    for (std::string const& name : names) {
        auto const cut = name.find(kSepInFile);
        if (cut == std::string::npos || cut == 0) continue;   // "empty.bin" 这类无族前缀的跳过
        // 族 = 第一段路径（'__' 之前的原样字符串，单个 '_' 是名字的一部分，不做替换）
        std::string prefix = name.substr(0, cut);
        prefix += '/';
        auto& family = index.families[prefix];
        family.prefix = prefix;
        family.files.push_back(name);
    }
    index.scanOk = true;
    // logDebug 而不是 logInfo：模板目录是"我们自己的缓存状态"，不是玩家要看的运行事件。
    // 真机上这一行原来占 21 行控制台（每个 worker 一次），而它说的是同一件事。
    logDebug("[struct] 模板目录 {} 族={} 模板={}", index.packDir, index.families.size(), names.size());
    return index;
}

// 进程级只读索引（第一次调用触发上面那遍扫描；C++11 起函数局部 static 的初始化线程安全）。
SharedIndex const& sharedIndex() {
    static SharedIndex const s = buildIndex();
    return s;
}

// 族查找（只读索引）
TemplateFamily const* familyOf(std::string_view prefix) {
    SharedIndex const& index = sharedIndex();
    if (!index.scanOk) return nullptr;
    auto const it = index.families.find(std::string(prefix));
    return it == index.families.end() ? nullptr : &it->second;
}

// 某条模板路径在族里允许的候选文件名（已排序）。tail 为空 = 整族；否则只有那一个变体。
// 返回空 vector = 族不存在或该变体缺失（调用方按"本候选不建"处理）。
std::vector<std::string const*> candidateFiles(std::string_view templatePath, TemplateFamily const& family,
                                              std::string& onlyName) {
    std::vector<std::string const*> out;
    std::string_view                prefix;
    std::string_view                tail;
    splitPrefix(templatePath, prefix, tail);
    if (tail.empty()) {
        out.reserve(family.files.size());
        for (std::string const& file : family.files) out.push_back(&file);
        return out;
    }
    onlyName = fileNameOf(templatePath);
    for (std::string const& file : family.files)
        if (file == onlyName) out.push_back(&file);
    return out;
}

// 取模板（命中缓存直接用）。未命中时读盘 + 解析，替换最久未用的槽位。
NbtTemplate const* templateFor(std::string const& path) {
    TemplateStore& s = store();
    std::string const& packDir = sharedIndex().packDir;
    ++s.tick;
    for (auto& slot : s.cache) {
        if (slot.path == path && slot.tpl.ok) {
            slot.tick = s.tick;
            return &slot.tpl;
        }
    }
    if (isKnownMissingTemplate(path)) {
        noteMissingTemplate(path, "已证实读不出");   // 只累加统计，不再打日志
        return nullptr;
    }
    size_t victim = 0;
    for (size_t i = 1; i < s.cache.size(); ++i)
        if (s.cache[i].tick < s.cache[victim].tick) victim = i;
    // 空槽位（path 为空）优先级最高
    for (size_t i = 0; i < s.cache.size(); ++i)
        if (s.cache[i].path.empty()) {
            victim = i;
            break;
        }
    LoadedTemplate& slot = s.cache[victim];
    slot.path            = path;
    slot.tick            = s.tick;
    // 路径统一用 '/' 拼：Windows 也接受，日志里就不会出现 "packs/structures\xxx.bin" 这种混用。
    slot.tpl             = loadPackTemplate(std::string(packDir) + "/" + path);
    if (!slot.tpl.ok) {
        // 单个池元素的模板缺失**不是**初始化失败（H4 的 logInfo 留给"禁用生成"级事态）：
        // 走 logDebug + 每模板每线程只记一次（原因见 structures/StructureTemplateMissing.h）。
        noteMissingTemplate(path, slot.tpl.error);
        return nullptr;
    }
    return &slot.tpl;
}

} // namespace rupina::structures::detail

namespace rupina::structures {

std::filesystem::path structurePackDir() {
    // 两个候选与 world/StructureCatalog.cpp 的 findStructureCatalogPath 同源；
    // 那边找的是 catalog.json 文件，这边要的是目录。改候选必须两处一起改。
    constexpr char const* kCandidates[] = {"mods/Rupina/packs/structures", "packs/structures"};
    std::error_code ec;
    for (char const* candidate : kCandidates)
        if (std::filesystem::is_directory(std::filesystem::path(candidate), ec)) return candidate;
    return {};
}

TemplateFamily const* findTemplateFamily(std::string_view prefix) { return detail::familyOf(prefix); }

bool templateFamilyFootprint(std::string_view templatePath, int& maxX, int& maxZ) {
    std::string_view familyKey;
    std::string_view tail;
    detail::splitPrefix(templatePath, familyKey, tail);
    TemplateFamily const* family = detail::familyOf(familyKey);
    if (!family || family->files.empty()) return false;
    std::string                    onlyName;
    std::vector<std::string const*> const files = detail::candidateFiles(templatePath, *family, onlyName);
    if (files.empty()) return false;
    int mx = 0;
    int mz = 0;
    for (std::string const* file : files) {
        // 只读 14 字节头（magic 4 + version 2 + flags 2 + size 6）拿尺寸，不解析体素：
        // 折算 span 时要把整族都看一遍，全文解析（几百 KB）没必要。
        std::ifstream in(std::string(detail::sharedIndex().packDir) + "/" + *file, std::ios::binary);
        if (!in) return false;
        std::array<char, 14> head{};
        in.read(head.data(), std::streamsize(head.size()));
        if (in.gcount() != std::streamsize(head.size())) return false;
        auto le16 = [&head](int at) {
            return int(int16_t(uint16_t(uint8_t(head[size_t(at)])) | (uint16_t(uint8_t(head[size_t(at) + 1])) << 8)));
        };
        mx = std::max(mx, le16(8));
        mz = std::max(mz, le16(12));
    }
    if (mx <= 0 || mz <= 0) return false;
    maxX = mx;
    maxZ = mz;
    return true;
}

uint16_t internTemplateState(std::string_view stateString) {
    if (detail::isAirState(stateString)) return 0;   // 净空走枚举那一路
    detail::TemplateStore& s = detail::store();
    auto const     it = s.stateIndex.find(std::string(stateString));
    if (it != s.stateIndex.end()) return it->second;
    if (int(s.states.size()) >= kMaxTemplateStates) {
        ++s.stateOverflow;
        return 0;
    }
    s.states.emplace_back(stateString);
    uint16_t const id = uint16_t(s.states.size());   // 下标 + 1（0 保留）
    s.stateIndex.emplace(s.states.back(), id);
    return id;
}

char const* templateStateName(uint16_t stateId) {
    detail::TemplateStore const& s = detail::store();
    if (stateId == 0 || size_t(stateId) > s.states.size()) return nullptr;
    return s.states[size_t(stateId) - 1].c_str();
}

int templateStateCount() { return int(detail::store().states.size()); }

} // namespace rupina::structures
