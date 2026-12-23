// 模板读不出的登记表（去重 + 统计 + 负缓存）。语义与取舍见头文件。
//
#include "structures/StructureTemplateMissing.h"

#include "structures/Log.h"

#include <map>
#include <string>

namespace rupina::structures::detail {
namespace {

constexpr int kMaxTrackedTemplates = 128;

// 汇总行最多列几个模板名（再多就只用"另有 N 个"概括，免得一行日志几百字符）
constexpr int kMaxListedTemplates = 8;

struct MissingTable {
    std::map<std::string, MissingTemplateHits> entries;   // std::map：遍历顺序确定（统计输出稳定）
    int                                        totalHits = 0;
    LogThrottle                                templateLog;   // 每个模板第一次那条的节流
    LogThrottle                                summaryLog;    // 汇总行节流
};

MissingTable& table() {
    static thread_local MissingTable t;
    return t;
}

} // namespace

bool noteMissingTemplate(std::string const& path, std::string const& why) {
    MissingTable& t   = table();
    auto const    hit = t.entries.find(path);
    if (hit != t.entries.end()) {
        ++hit->second.hits;
        ++t.totalHits;
        return false;
    }
    ++t.totalHits;
    if (int(t.entries.size()) >= kMaxTrackedTemplates) return false;   // 满了：只计数，不再登记
    MissingTemplateHits entry;
    entry.path = path;
    entry.hits = 1;
    entry.why  = why;
    t.entries.emplace(path, std::move(entry));
    // 只有"第一次见到这个模板"才打一行，且按 §7.5 采样；
    // 降到 logDebug：单个池元素的模板缺失不是"初始化失败"，不该进控制台（H4 的 logInfo 留给禁用级事态）。
    if (t.templateLog.tick(logSampleEvery()))
        logDebug("[struct] 模板读不出 | {} 原因={}（跳过这个元素，按 fallback 继续装配；每个模板每线程只记一次）",
                 path, why);
    return true;
}

bool isKnownMissingTemplate(std::string const& path) {
    return table().entries.find(path) != table().entries.end();
}

void reportMissingTemplates() {
    MissingTable& t = table();
    if (t.entries.empty()) return;
    if (!t.summaryLog.tick(logSampleEvery())) return;
    std::string listed;
    int         shown = 0;
    for (auto const& item : t.entries) {
        if (shown >= kMaxListedTemplates) break;
        if (!listed.empty()) listed += ' ';
        listed += item.first;
        listed += "×";
        listed += std::to_string(item.second.hits);
        ++shown;
    }
    if (int(t.entries.size()) > shown) listed += " 另有" + std::to_string(t.entries.size() - shown) + "个";
    logDebug("[struct] 缺失模板汇总 | 模板={} 次数={} 清单={}", t.entries.size(), t.totalHits, listed);
}

void clearMissingTemplates() {
    MissingTable& t = table();
    t.entries.clear();
    t.totalHits = 0;
    t.templateLog.reset();
    t.summaryLog.reset();
}

int missingTemplateCount() { return int(table().entries.size()); }

MissingTemplateHits missingTemplateAt(int index) {
    MissingTable const& t = table();
    if (index < 0 || index >= int(t.entries.size())) return MissingTemplateHits{};
    auto it = t.entries.begin();
    for (int i = 0; i < index; ++i) ++it;
    return it->second;
}

int missingTemplateTotalHits() { return table().totalHits; }

} // namespace rupina::structures::detail
