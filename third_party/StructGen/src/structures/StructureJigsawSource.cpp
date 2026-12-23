// 拼图装配的模板源（S4-⑤ 从 StructureJigsawAssemble.cpp 拆出，R401 单文件 ≤400 行）：
#include "structures/StructureJigsawAssemble.h"

#include "structures/StructureTemplate.h"
#include "structures/StructureTemplateInternal.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace rupina::structures {
namespace {

std::string_view stripNamespace(std::string_view id) {
    auto const cut = id.find(':');
    return cut == std::string_view::npos ? id : id.substr(cut + 1);
}

} // namespace

VanillaPool const* findJigsawPool(JigsawWorldgen const& worldgen, char const* poolId) {
    if (!poolId) return nullptr;
    std::string_view const want = stripNamespace(poolId);
    for (VanillaPool const& pool : worldgen.pools)
        if (pool.id == want) return &pool;
    return nullptr;
}

void templatePathToFile(char const* templatePath, char* out, int cap) {
    if (!out || cap <= 0 || !templatePath) return;
    constexpr char const kNamespace[] = "minecraft:";
    constexpr size_t     kNamespaceLen = sizeof(kNamespace) - 1;
    if (std::strncmp(templatePath, kNamespace, kNamespaceLen) == 0) templatePath += kNamespaceLen;
    int n = 0;
    for (char const* p = templatePath; *p && n < cap - 5; ++p) {
        if (*p == '/') {
            out[n++] = '_';
            out[n++] = '_';
        } else {
            out[n++] = *p;
        }
    }
    char const suffix[5] = {'.', 'b', 'i', 'n', '\0'};
    for (int i = 0; i < 4 && n < cap - 1; ++i) out[n++] = suffix[i];
    out[n] = '\0';
}

namespace {

class PackTemplateSource final : public JigsawTemplateSource {
public:
    bool load(char const* templatePath, JigsawTemplateView& out) override {
        ++mLoads;
        std::string const key = templatePath ? templatePath : "";
        auto              hit = mCache.find(key);
        Entry const*      entry = nullptr;
        if (hit == mCache.end()) {
            entry = loadSlow(key);   // 未命中：读 .bin（可能真的读不出 → nullptr）
        } else {
            hit->second.tick = ++mTick;   // 命中：刷新"最久没被问过"的标记
            entry            = &hit->second;
        }
        if (!entry) return false;
        out.sizeX          = entry->sizeX;
        out.sizeY          = entry->sizeY;
        out.sizeZ          = entry->sizeZ;
        out.connectors     = entry->connectors;
        out.connectorCount = entry->connectorCount;
        return true;
    }

    int loadCount() const { return mLoads; }

private:
    static constexpr int kConnectorBuffer = 16;    // 单个模板最多 16 个连接器（实测古城 5 个）
    static constexpr int kCacheCap        = 256;   // 每个线程最多记住 256 个模板的连接器

    struct Entry {
        int                sizeX = 0;
        int                sizeY = 0;
        int                sizeZ = 0;
        int                connectorCount = 0;
        uint32_t           tick = 0;   // 最近一次被问的序号（LRU 依据）
        TemplateConnector  connectors[kConnectorBuffer] = {};
    };

    Entry const* loadSlow(std::string const& templatePath) {
        char file[96] = {};
        templatePathToFile(templatePath.c_str(), file, sizeof(file));
        NbtTemplate const* tpl = detail::templateFor(file);
        if (!tpl) return nullptr;
        if (int(mCache.size()) >= kCacheCap) evictLeastRecent();
        Entry entry;
        entry.sizeX          = tpl->size[0];
        entry.sizeY          = tpl->size[1];
        entry.sizeZ          = tpl->size[2];
        entry.connectorCount = collectConnectors(*tpl, entry.connectors, kConnectorBuffer);
        entry.tick           = ++mTick;
        auto const inserted  = mCache.emplace(templatePath, entry);
        return &inserted.first->second;
    }

    void evictLeastRecent() {
        auto victim = mCache.begin();
        for (auto it = mCache.begin(); it != mCache.end(); ++it)
            if (it->second.tick < victim->second.tick) victim = it;
        mCache.erase(victim);   // 纯记忆：丢了重读得到逐位相同的尺寸/连接器
    }

    std::map<std::string, Entry> mCache;
    uint32_t                     mTick  = 0;
    int                          mLoads = 0;
};

} // namespace

JigsawTemplateSource& packTemplateSource() {
    static thread_local PackTemplateSource source;
    return source;
}

int jigsawTemplateLoads() {
    // 诊断：装配一次到底读了多少个模板（性能归因用；0 = 还没装配过）
    return static_cast<PackTemplateSource&>(packTemplateSource()).loadCount();
}

} // namespace rupina::structures
