#pragma once

#include "core/java/JavaPack.h"

#include <unordered_map>

namespace tessera::java::baking {

using Deps = std::vector<uint32_t>;
inline constexpr char kSharedProblem = '\x01'; // 在合并单元时去重的共享诊断

// 每个工作线程独立编号。跨线程共享的缓存只保存原始文件键，不引用别人的编号。
class BakeInputs {
public:
    explicit BakeInputs(BakeOptions const& options);
    BakeInputs(BakeInputs const&) = delete;
    BakeInputs& operator=(BakeInputs const&) = delete;

    BakeOptions const& options() const { return mOpt; }
    void note(char kind, std::string const& key);
    size_t mark() const { return mLog.size(); }
    void rewind(size_t from) { mLog.resize(from); }
    Deps since(size_t from) const;
    void replay(Deps const& deps);
    std::vector<BakeInput> exportKeys(Deps const& deps) const;
    Deps importKeys(std::vector<BakeInput> const& keys);

private:
    uint32_t intern(char kind, std::string const& key);

    BakeOptions                               mOpt;
    std::unique_ptr<Assets>                   mPack, mVanilla;
    std::unordered_map<std::string, uint32_t> mInputIds;
    std::vector<BakeInput>                    mInputList;
    Deps                                      mLog;
};

} // namespace tessera::java::baking
