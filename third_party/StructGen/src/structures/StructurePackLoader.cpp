// 双格式结构包加载器：共享工具（降级记账 / JSON 只读访问 / 目录枚举）与模板入口。
// 包遍历与编排在 StructurePackLoaderPacks.cpp；字段折算在 StructurePackLoaderFormats.cpp。
#include "structures/StructurePackLoaderInternal.h"

#include "structures/Log.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

namespace rupina::structures::detail {
namespace {

void setText(char* dst, size_t cap, std::string const& text) {
    if (cap == 0) return;
    size_t const n = std::min(text.size(), cap - 1);
    std::memcpy(dst, text.data(), n);
    dst[n] = '\0';
}

template <typename T, typename Check>
bool readField(Json const& obj, std::string_view key, T& out, std::string& why, bool required, Check check,
               char const* what) {
    if (!obj.is_object()) {
        why = "不是 JSON 对象";
        return false;
    }
    auto const it = obj.find(key);
    if (it == obj.end()) {
        if (required) {
            why = "缺失（必填）";
            return false;
        }
        return true;
    }
    if (!check(*it)) {
        why = std::string("类型应为 ") + what + "，实际 " + it->type_name();
        return false;
    }
    out = it->get<T>();
    return true;
}

} // namespace

std::string relOf(PackCtx const& ctx, Path const& path) {
    return std::filesystem::relative(path, ctx.root).generic_string();
}

void pushIssue(PackStats& stats, std::string const& file, char const* field, char const* expect,
               std::string const& actual) {
    if (stats.issueCount < int(stats.issues.size())) {
        PackIssue& issue = stats.issues[size_t(stats.issueCount++)];
        setText(issue.file, sizeof(issue.file), file);
        setText(issue.field, sizeof(issue.field), field ? field : "?");
        setText(issue.expect, sizeof(issue.expect), expect ? expect : "?");
        setText(issue.actual, sizeof(issue.actual), actual);
    } else {
        ++stats.issueOverflow;
    }
    logInfo("[struct] 数据包降级 | 文件={} 字段={} 期望={} 实际={}", file, field ? field : "?",
            expect ? expect : "?", actual);
}

void noteUnknownKeys(PackCtx& ctx, std::string const& file, Json const& obj,
                     std::initializer_list<std::string_view> known) {
    if (!obj.is_object()) return;
    for (auto const& item : obj.items()) {
        bool hit = false;
        for (std::string_view const key : known)
            if (item.key() == key) {
                hit = true;
                break;
            }
        if (hit) continue;
        ++ctx.out->stats.unknownFields;
        pushIssue(ctx.out->stats, file, item.key().c_str(), "已知字段", "未知字段（已记账，未参与解析）");
    }
}

Json const* child(Json const& obj, std::string_view key) {
    if (!obj.is_object()) return nullptr;
    auto const it = obj.find(key);
    if (it == obj.end() || !it->is_object()) return nullptr;
    return &*it;
}

bool tryInt(Json const& obj, std::string_view key, int& out, std::string& why, bool required) {
    return readField<int>(obj, key, out, why, required,
                          [](Json const& v) { return v.is_number_integer(); }, "整数");
}

bool tryDouble(Json const& obj, std::string_view key, double& out, std::string& why, bool required) {
    return readField<double>(obj, key, out, why, required, [](Json const& v) { return v.is_number(); }, "数字");
}

bool tryString(Json const& obj, std::string_view key, std::string& out, std::string& why, bool required) {
    return readField<std::string>(obj, key, out, why, required,
                                  [](Json const& v) { return v.is_string(); }, "字符串");
}

bool tryBool(Json const& obj, std::string_view key, bool& out, std::string& why, bool required) {
    return readField<bool>(obj, key, out, why, required, [](Json const& v) { return v.is_boolean(); }, "bool");
}

bool readTextFile(Path const& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool readJsonFile(PackCtx& ctx, Path const& path, Json& out) {
    std::string       text;
    std::string const rel = relOf(ctx, path);
    if (!readTextFile(path, text)) {
        pushIssue(ctx.out->stats, rel, "文件", "可读的 JSON 文件", "读不出来（权限/占用？）");
        return false;
    }
    try {
        out = Json::parse(text);
    } catch (std::exception const& e) {
        pushIssue(ctx.out->stats, rel, "JSON", "可解析的 JSON", e.what());
        return false;
    }
    return true;
}

std::vector<Path> subDirs(Path const& dir) {
    std::vector<Path> out;
    std::error_code   ec;
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (auto const& entry : std::filesystem::directory_iterator(dir, ec))
        if (entry.is_directory(ec)) out.push_back(entry.path());
    std::sort(out.begin(), out.end());   // 固定顺序 → 结果与目录枚举顺序无关
    return out;
}

std::vector<Path> jsonFiles(Path const& dir) {
    std::vector<Path> out;
    std::error_code   ec;
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (auto const& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".json") continue;
        out.push_back(entry.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace rupina::structures::detail

namespace rupina::structures {

NbtTemplate loadStructureTemplate(std::filesystem::path const& path) { return loadNbt(path); }

} // namespace rupina::structures
