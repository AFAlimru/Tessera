#pragma once

#include "core/java/PackCheck.h"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

namespace tessera::java { class Assets; }
namespace tessera::game::catalog {

// 纯数据快照，可跨线程移交。stamp 同时标识包来源、说明文件和当前生效的图标。
struct Row {
    std::string   name, title, description;
    std::string   oldVersion; // a Java pack for an older Minecraft: the version it is for
    bool          on{}, javaEdition{};
    std::uint64_t stamp{};
};

struct Snapshot {
    std::vector<Row>         rows;
    std::vector<std::string> skipped;
    std::set<std::string>    ids;
    bool                     ok{};
    size_t                   reused{};
};

// 每个目录工作线程只持有一代预览索引。每次重新枚举、重读启停顺序，绝不复用编辑草稿。
class Index {
public:
    Snapshot refresh(std::stop_token stop);
private:
    struct Metadata {
        Row row;
        std::string uuid;
        std::uint64_t sourceStamp{};
        std::shared_ptr<java::Assets> preview;
    };
    std::map<std::string, Metadata> previous;
};

// Looks for errors in one pack; the game sets how (nothing is checked until then). Any thread.
using Checker = std::function<std::optional<java::PackCheck>(java::Assets const&, std::stop_token)>;
void setChecker(Checker checker);
class Checks {
public:
    // Null when it could not be checked. A pack file is checked once; a folder each time, as its files may be edited.
    std::shared_ptr<java::PackCheck const> get(std::string const& name, std::stop_token stop);
private:
    std::map<std::string, std::pair<std::uint64_t, std::shared_ptr<java::PackCheck const>>> mDone;
};

// 只枚举一次，不读取图标。取消或目录不可读时 ok 为 false，不能据此保存空列表。
Snapshot scan(std::stop_token stop);

// 按需读取 PNG 原始字节；来源已变、无图标或读取失败时返回空值。
std::optional<std::string> icon(std::string const& name, std::uint64_t stamp);
std::string                flatten(nlohmann::json const& text);

} // namespace tessera::game::catalog
