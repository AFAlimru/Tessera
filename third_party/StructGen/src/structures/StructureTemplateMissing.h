#pragma once

// 模板读不出的登记表（结构模板缺失处理，2026-11-22）。
#include <cstdint>
#include <string>

namespace rupina::structures::detail {

// 一个读不出的模板与它被问到的次数
struct MissingTemplateHits {
    std::string path;          // 模板路径（与池元素/装配器同一套写法："ancient_city/walls/x"）
    int         hits = 0;      // 被问到的次数（去重后的累计值，不是日志行数）
    std::string why;           // 第一次的原因（"打不开文件" 这类）
};

// 记一次"模板读不出"。返回 true = 本线程第一次见到这个模板（日志只在这一次真正打出去）。
// 达到登记上限后不再新增条目，但调用方仍然得到 false（视作"不是第一次"，不刷屏）。
bool noteMissingTemplate(std::string const& path, std::string const& why);

// 这个模板是否已被证实读不出（负缓存；同时用于跳过重复读盘与重复日志）
bool isKnownMissingTemplate(std::string const& path);

// 采样输出一行汇总（logDebug）：本线程登记过的所有读不出模板 + 各几次。
// 由装配收尾调用一次；走 LogThrottle，前 kLogFirstAlways 次必打、之后按 logEveryChunks 采样。
void reportMissingTemplates();

void                clearMissingTemplates();
int                 missingTemplateCount();
MissingTemplateHits missingTemplateAt(int index);   // 按路径排序（std::map）；越界返回空条目
int                 missingTemplateTotalHits();

} // namespace rupina::structures::detail
