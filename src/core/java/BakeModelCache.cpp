#include "core/java/BakeModelCache.h"

#include "core/java/BakeJson.h"

#include <algorithm>
#include <format>
#include <utility>

namespace tessera::java::baking {

SharedModels::Entry const* SharedModels::find(std::string const& name) {
    std::lock_guard lock(mIndex);
    auto it = mReady.find(name);
    return it == mReady.end() ? nullptr : &it->second;
}

SharedModels::Entry const& SharedModels::publish(std::string const& name, Entry entry) {
    std::lock_guard lock(mIndex);
    return mReady.emplace(name, std::move(entry)).first->second;
}

ModelPtr ModelCache::use(Local const& local, bool replay) {
    // 共享诊断随使用它的每个单元记录，归并时只保留首次出现的位置。
    if (local.problems)
        for (auto const& problem : *local.problems) mProblems.push_back(kSharedProblem + problem);
    if (replay) mInputs.replay(local.deps);
    return local.model;
}

ModelPtr ModelCache::bind(std::string const& name, SharedModels::Entry const& entry) {
    Local local{entry.model, mInputs.importKeys(entry.inputs), &entry.problems};
    return use(mLocal.emplace(name, std::move(local)).first->second, true);
}

ModelPtr ModelCache::load(std::string const& ref) {
    std::string const name = stripNs(ref);
    constexpr size_t kMaxParents = 64; // 沿用模型继承链深度上限，命中前也必须检查
    if (mParents.size() >= kMaxParents || std::ranges::find(mParents, name) != mParents.end())
        throw MissingModel{name + " (parent cycle or depth limit)"};

    if (auto it = mLocal.find(name); it != mLocal.end()) return use(it->second, true);
    if (!mShared) return resolve(name);
    if (auto entry = mShared->find(name)) return bind(name, *entry);

    // 只有根节点未命中才获取解析锁。嵌套请求复用根的锁，不等待另一个父节点；
    // 查询索引时不持锁等待解析，故 A→B 和 B→A 不会各自占住一个未完成的条目。
    if (!mParents.empty()) return resolve(name);
    std::lock_guard lock(mShared->mResolve);
    if (auto entry = mShared->find(name)) return bind(name, *entry);
    return resolve(name);
}

ModelPtr ModelCache::resolve(std::string const& name) {
    struct Pop {
        std::vector<std::string>& stack;
        ~Pop() { stack.pop_back(); }
    };
    mParents.push_back(name);
    Pop guard{mParents};

    size_t const from = mInputs.mark(), problemsFrom = mProblems.size();
    auto const& opt = mInputs.options();
    auto model = readNamedModel(*opt.pack, opt.vanilla, name, [this](auto const& ref) { return load(ref); }, mProblems);
    Local local{model, opt.trackUnits ? mInputs.since(from) : Deps{}};
    if (mShared) {
        SharedModels::Entry entry{model, mInputs.exportKeys(local.deps), {}};
        for (size_t i = problemsFrom; i < mProblems.size(); ++i) {
            auto const& p = mProblems[i];
            entry.problems.push_back(!p.empty() && p[0] == kSharedProblem ? p.substr(1) : p);
        }
        mProblems.resize(problemsFrom);
        local.problems = &mShared->publish(name, std::move(entry)).problems;
    }
    // 首次读取已记录输入，不再回放；解析抛出时不缓存失败或半成品。
    return use(mLocal.emplace(name, std::move(local)).first->second, false);
}

ModelPtr ModelCache::icon(std::string const& ref) {
    try {
        if (!ref.ends_with(".json")) return load(ref);
        auto m = readIconFile(*mInputs.options().pack, ref, [this](auto const& parent) { return load(parent); });
        if (m && !mShared) mLocal["@icon"].model = m;
        return m;
    } catch (MissingModel const&) {
        return nullptr;
    } catch (Json::exception const& e) { // 类型不对的字段只让这个图标不可用
        mProblems.push_back(std::format("{}: cannot be read ({})", ref, e.what()));
        return nullptr;
    }
}

} // namespace tessera::java::baking
