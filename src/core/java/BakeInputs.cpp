#include "core/java/BakeInputs.h"

#include <algorithm>
#include <utility>

namespace tessera::java::baking {
namespace {

class TrackedAssets final : public Assets {
public:
    TrackedAssets(Assets const* inner, bool vanilla, BakeInputs& log) : mInner(inner), mVanilla(vanilla), mLog(log) {}

    std::optional<std::string> read(std::string const& path) const override {
        record('r', path);
        return mInner ? mInner->read(path) : std::nullopt;
    }

    std::vector<std::string> readAll(std::string const& path) const override {
        record('a', path);
        return mInner ? mInner->readAll(path) : std::vector<std::string>{};
    }

    std::vector<std::string> list(std::string const& prefix) const override {
        record('l', prefix);
        return mInner ? mInner->list(prefix) : std::vector<std::string>{};
    }

private:
    // 资源缺失也要记下来，下次烘焙它可能已存在。
    void record(char kind, std::string const& key) const {
        if (mVanilla) mLog.note('v', {});
        else mLog.note(kind, key);
    }

    Assets const* mInner;
    bool          mVanilla;
    BakeInputs&   mLog;
};

} // namespace

BakeInputs::BakeInputs(BakeOptions const& options) : mOpt(options) {
    if (!mOpt.trackUnits) return;
    mPack        = std::make_unique<TrackedAssets>(mOpt.pack, false, *this);
    mOpt.pack    = mPack.get();
    mVanilla     = std::make_unique<TrackedAssets>(mOpt.vanilla, true, *this);
    mOpt.vanilla = mVanilla.get();
    if (mOpt.packBedrockTexture)
        mOpt.packBedrockTexture = [this, f = mOpt.packBedrockTexture](std::string const& n) {
            note('u', n);
            return f(n);
        };
    if (mOpt.fallbackTexture)
        mOpt.fallbackTexture = [this, f = mOpt.fallbackTexture](std::string const& n) {
            note('t', n);
            return f(n);
        };
}

uint32_t BakeInputs::intern(char kind, std::string const& key) {
    std::string id(1, kind);
    id += key;
    auto [it, added] = mInputIds.emplace(std::move(id), uint32_t(mInputList.size()));
    if (added) mInputList.push_back(BakeInput{kind, key});
    return it->second;
}

void BakeInputs::note(char kind, std::string const& key) {
    mLog.push_back(intern(kind, key));
}

Deps BakeInputs::since(size_t from) const {
    Deps d(mLog.begin() + std::ptrdiff_t(from), mLog.end());
    std::sort(d.begin(), d.end());
    d.erase(std::unique(d.begin(), d.end()), d.end());
    return d;
}

void BakeInputs::replay(Deps const& d) {
    if (mOpt.trackUnits) mLog.insert(mLog.end(), d.begin(), d.end());
}

std::vector<BakeInput> BakeInputs::exportKeys(Deps const& deps) const {
    std::vector<BakeInput> keys;
    keys.reserve(deps.size());
    for (uint32_t id : deps) keys.push_back(mInputList[id]);
    return keys;
}

Deps BakeInputs::importKeys(std::vector<BakeInput> const& keys) {
    Deps deps;
    deps.reserve(keys.size());
    for (auto const& i : keys) deps.push_back(intern(i.kind, i.key));
    return deps;
}

} // namespace tessera::java::baking
