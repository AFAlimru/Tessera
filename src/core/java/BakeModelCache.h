#pragma once

#include "core/java/BakeInputs.h"
#include "core/java/BakeModel.h"

#include <mutex>

namespace tessera::java::baking {

// 一次烘焙共享，先于工作线程创建，所有线程退出后才销毁。只发布完整的不可变模型。
class SharedModels {
    friend class ModelCache;
    struct Entry {
        ModelPtr                 model;
        std::vector<BakeInput>   inputs;
        std::vector<std::string> problems;
    };

    Entry const* find(std::string const& name);
    Entry const& publish(std::string const& name, Entry entry);

    std::mutex                   mResolve; // 只保护尚未解析的整条父链
    std::mutex                   mIndex;   // 只保护索引查找与发布，不跨 I/O
    std::map<std::string, Entry> mReady;
};

class ModelCache {
public:
    ModelCache(BakeInputs& inputs, std::vector<std::string>& problems) : mInputs(inputs), mProblems(problems) {}
    void share(SharedModels& models) { mShared = &models; }
    ModelPtr load(std::string const& ref);
    ModelPtr icon(std::string const& ref);

private:
    struct Local {
        ModelPtr                        model;
        Deps                            deps;
        std::vector<std::string> const* problems = nullptr;
    };

    ModelPtr use(Local const& local, bool replay);
    ModelPtr bind(std::string const& name, SharedModels::Entry const& entry);
    ModelPtr resolve(std::string const& name);

    BakeInputs&                            mInputs;
    std::vector<std::string>&              mProblems;
    SharedModels*                          mShared = nullptr;
    std::unordered_map<std::string, Local> mLocal;
    std::vector<std::string>               mParents;
};

} // namespace tessera::java::baking
