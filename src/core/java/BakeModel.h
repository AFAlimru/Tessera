#pragma once

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tessera::java {
class Assets;

namespace baking {

struct P3 {
    double x = 0, y = 0, z = 0;
    double operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};

struct Face {
    std::string texture;
    std::string cullface;
    bool        hasUv = false;
    double      uv[4] = {0, 0, 0, 0};
    int         rotation  = 0;
    int         tintindex = -1;
};

struct Turn {
    double x = 0, y = 0, z = 0; // degrees
    bool   rescale = false;
    bool   turns() const { return x != 0 || y != 0 || z != 0; }
    P3     origin{8, 8, 8}; // Java 模型中心，像素单位
};

struct Element {
    P3                                        from, to;
    bool                                      shade = true;
    int                                       light = 0; // "light_emission": drawn at least this bright
    std::optional<Turn>                       turn;
    std::vector<std::pair<std::string, Face>> faces; // 文件顺序
};

struct TextureRef {
    std::string value;
    bool        plain = true; // 字符串而非带 sprite 键的对象
};

struct Model {
    std::map<std::string, TextureRef>            textures;
    std::shared_ptr<std::vector<Element> const>  elements;
    std::optional<std::array<double, 9>>         gui;
    std::string                                  guiLight;
    // 每种展示场景分别继承旋转、位移和缩放。
    std::map<std::string, std::array<double, 9>> display;
    bool                                         packShape = false; // the elements are from a pack's file, not Java's own
};

struct MissingModel {
    std::string name;
};

using ModelPtr = std::shared_ptr<Model const>;
using ParentLookup = std::function<ModelPtr(std::string const&)>;

// A model's or texture's name without "minecraft:" (a pack's own namespace stays: "mypack:block/x").
std::string stripNs(std::string_view name);
// The file such a name means: assetFile("textures", "block/x", ".png").
std::string assetFile(std::string_view folder, std::string_view name, std::string_view extension);
std::optional<std::string> resolveRef(Model const& model, std::string ref);

// 按名加载允许原版及内置回退；CIT 指定的文件只能来自当前包。
ModelPtr readNamedModel(Assets const& pack, Assets const* vanilla, std::string const& name,
                        ParentLookup const& parent, std::vector<std::string>& problems);
ModelPtr readIconFile(Assets const& pack, std::string const& path, ParentLookup const& parent);

} // namespace baking
} // namespace tessera::java
