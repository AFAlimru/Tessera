add_rules("mode.debug", "mode.release")

-- Local/offline builds can pre-register levimc-repo globally and set TESSERA_USE_GLOBAL_REPO=1.
if os.getenv("TESSERA_USE_GLOBAL_REPO") ~= "1" then
    add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")
end

add_requires("levilamina 26.60.9", {configs = {target_type = "client"}})
-- Fixed versions: with prelink v0.8.9 (2026-12-26) the build on GitHub no longer finds prelink.exe.
add_requires("levibuildscript 0.6.2")
add_requireconfs("**.prelink", {version = "v0.8.8", override = true})
add_requires("nlohmann_json v3.12.0", "stb 2025.03.14", "zlib v1.3.2")
-- The pack screen (Tessera's own window over the game).
add_requires("imgui v1.91.9", {configs = {shared = false, win32 = true, dx11 = true, dx12 = true, freetype = false}})

if not has_config("vs_runtime") then
    set_runtimes("MD")
end

-- LeviLamina 26.60 headers need the clang frontend (LLVM 22, clang-cl).
set_toolchains("clang-cl")

-- 只消费外部 SDK 的头文件和预编译静态库；不引入 StructGen 的构建目标。
-- TESSERA_SG_ROOT, else the released SDK (tools/fetch_structgen.ps1), else a StructGen checkout beside Tessera.
local sgSdk = path.join(os.projectdir(), "third_party", "StructGen")
local sgRoot = path.absolute(os.getenv("TESSERA_SG_ROOT") or (os.isfile(path.join(sgSdk, "StructGen.lib")) and sgSdk)
    or path.join(os.projectdir(), "..", "mods", "StructGen"))
-- The released SDK keeps its headers in include/ and the library at the top; a checkout in src/ and build/.
local sgInclude = path.join(sgRoot, os.isdir(path.join(sgRoot, "include", "structures")) and "include" or "src")
local sgLib = path.absolute(os.getenv("TESSERA_SG_LIB") or (os.isfile(path.join(sgRoot, "StructGen.lib")) and path.join(sgRoot, "StructGen.lib"))
    or path.join(sgRoot, "build", "windows", "x64", "release", "StructGen.lib"))
local sgData = path.join(sgRoot, "data", "blockmap")

local function stageMappings(dir, os)
    local versions = path.join(dir, "versions")
    if os.isdir(versions) then os.rm(versions) end
    os.cp(path.join(os.projectdir(), "versions"), dir)
    local old = path.join(dir, "data", "blockmap") -- where builds before put it
    if os.isdir(old) then os.rm(old) end
    local dst = path.join(versions, "blockmap") -- not in data/: updates keep that folder as it is
    os.mkdir(dst)
    local targets = path.join(sgData, "release_targets.json")
    os.cp(targets, dst)
    local releases = path.join(sgData, "releases")
    for _, file in ipairs(os.files(path.join(releases, "**"))) do
        local out = path.join(dst, path.relative(file, sgData))
        os.mkdir(path.directory(out))
        os.cp(file, out)
    end
end

local function linkStructGen()
    add_includedirs(sgInclude)
    add_links(sgLib)
    on_load(function (target)
        assert(os.isfile(sgLib), "Missing prebuilt StructGen.lib: " .. sgLib .. " (run tools/fetch_structgen.ps1, or set TESSERA_SG_ROOT / TESSERA_SG_LIB)")
        assert(os.isfile(path.join(sgInclude, "structures", "ReleaseBlockMap.h")), "Missing StructGen SDK: " .. sgRoot)
        target:add("includedirs", target:autogendir())
    end)
    before_build(function (target)
        -- 让静态库或烘焙输入的变化失效缓存，不再使用编译时钟。
        local entries = {hash.sha256(sgLib)}
        local files = os.files(path.join(os.projectdir(), "src", "core", "**"))
        -- 拆出的 JavaPacksSource/BakeStore 等也参与烘焙缓存身份，不能只哈希 JavaPacks.cpp。
        for _, pattern in ipairs({"JavaPacks*", "BakeStore*", "FolderPacks*", "PackSource*", "PackAssets*"}) do
            for _, file in ipairs(os.files(path.join(os.projectdir(), "src", "game", pattern))) do
                table.insert(files, file)
            end
        end
        table.sort(files)
        for _, f in ipairs(files) do
            table.insert(entries, path.relative(f, os.projectdir()) .. "=" .. hash.sha256(f))
        end
        import("core.base.bytes")
        local key = hash.sha256(bytes(table.concat(entries, "\n")))
        local out = path.join(target:autogendir(), "TesseraBakeId.h")
        local content = '#pragma once\n#define TESSERA_BAKE_ID "' .. key .. '"\n'
        if not os.isfile(out) or io.readfile(out) ~= content then
            os.mkdir(target:autogendir())
            io.writefile(out, content)
        end
    end)
end

target("tessera_tool_data")
    set_kind("phony")
    set_default(false)
    on_build(function (target) stageMappings(target:targetdir(), os) end)
target_end()

-- Resource packs are NOT bundled: LeviLamina would auto-mount mods/<name>/resource_packs/*,
-- forcing the effect on. Packs (packs/TesseraDemo, converted ones under local/) are
-- installed as normal resource packs so players switch them in Global Resources.
-- The one exception is made at run time: src/game/Entities.cpp writes the mob files of the
-- player's own Java packs to resource_packs/TesseraMobs (empty when there are none).

target("Tessera")
    linkStructGen()
    add_rules("@levibuildscript/linkrule")
    add_rules("@levibuildscript/modpacker", {modVersion = "1.3.3"})
    add_cxflags("/utf-8", "/W4", "/EHs")
    add_cxflags(
        "-Wno-microsoft-cast",
        "-Wno-invalid-offsetof",
        "-Wno-c++2b-extensions",
        "-Wno-microsoft-include",
        "-Wno-overloaded-virtual",
        "-Wno-ignored-qualifiers",
        "-Wno-missing-field-initializers",
        "-Wno-potentially-evaluated-expression",
        "-Wno-pragma-system-header-outside-header",
        {tools = {"clang_cl"}}
    )
    add_defines("NOMINMAX", "UNICODE")
    add_packages("levilamina", "nlohmann_json", "stb", "zlib", "imgui")
    add_syslinks("user32", "shell32", "imm32", "d3d11", "d3d12", "dxgi") -- keys, the pack screen's overlay
    set_kind("shared")
    set_languages("c++20")
    set_symbols("debug")
    add_files("src/**.cpp")
    add_includedirs("src", "include", "third_party")
    after_build(function (target)  -- the icon ModMenuBE shows for Tessera (it looks for icon.png in the mod folder)
        local dir = path.join(os.projectdir(), "bin", "Tessera")
        os.mkdir(dir)
        os.cp(path.join(os.projectdir(), "icon.png"), dir)
        stageMappings(dir, os)
        local notices = path.join(dir, "licenses", "StructGen")
        os.mkdir(notices)
        os.cp(path.join(sgRoot, "LICENSE"), notices)
        os.cp(path.join(sgRoot, "NOTICE"), notices)
        os.cp(path.join(os.projectdir(), "THIRD_PARTY_NOTICES.md"), dir)
        os.cp(path.join(os.projectdir(), "LICENSE"), dir)
        os.cp(path.join(os.projectdir(), "COPYING"), dir)
    end)

-- Offline check of the native Java-pack baker (src/core/java).
-- Build: xmake build bake_test
target("bake_test")
    linkStructGen()
    add_deps("tessera_tool_data")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE")
    add_files("tools/bake_test/main.cpp", "src/core/java/*.cpp", "src/core/item/*.cpp", "src/core/entity/*.cpp")
    add_includedirs("src")
    add_packages("nlohmann_json", "stb", "zlib")

-- Pack author tool (no game needed): check / preview / pack. See docs/tool.md.
-- Build: xmake build tessera_tool
target("tessera_tool")
    linkStructGen()
    add_deps("tessera_tool_data")
    set_kind("binary")
    set_default(false)
    set_basename("tessera-tool")
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE")
    add_files("tools/tessera_tool/main.cpp", "src/core/java/*.cpp", "src/core/item/*.cpp", "src/core/ctm/*.cpp")
    add_includedirs("src")
    add_packages("nlohmann_json", "stb", "zlib")
    add_syslinks("shell32")

target("sg_test")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE")
    add_deps("tessera_tool_data")
    linkStructGen()
    add_files("tools/sg_test/main.cpp", "src/core/java/Mappings.cpp", "src/core/java/PackVersion.cpp", "src/core/java/Profiles.cpp")
    add_includedirs("src")
    add_packages("nlohmann_json", "zlib")

target("pack_menu_test")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE")
    add_files("tools/pack_menu_test/main.cpp", "src/core/java/Image.cpp", "src/core/java/PackVersion.cpp", "src/core/java/ZipAssets.cpp",
              "src/core/java/PackCheck.cpp", "src/core/java/BakeModel.cpp", "src/core/java/BedrockNames.cpp", "src/core/java/Builtin*.cpp",
              "src/game/PackCatalog.cpp", "src/game/PackSource.cpp", "src/game/PackAssets.cpp",
              "src/ui/MenuWork.cpp", "src/ui/MenuMetrics.cpp", "src/ui/PackScreen.cpp", "src/ui/PackRows.cpp",
              "src/ui/PackTexts.cpp", "src/ui/PackView.cpp", "src/ui/OreTheme.cpp", "src/ui/Fonts.cpp")
    add_includedirs("src")
    add_packages("nlohmann_json", "stb", "zlib", "imgui")
    add_syslinks("shell32", "user32", "imm32")

target("bake_store_test")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE")
    add_files("tools/bake_store_test/main.cpp", "src/game/BakeStore.cpp", "src/game/BakeStoreCodec.cpp")
    add_includedirs("src")

target("bake_assert")
    linkStructGen()
    add_deps("tessera_tool_data")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE")
    add_files("tools/bake_assert/main.cpp", "src/core/Rules.cpp", "src/core/java/*.cpp", "src/core/item/*.cpp", "src/core/entity/*.cpp")
    add_includedirs("src")
    add_packages("nlohmann_json", "stb", "zlib")

-- 无游戏和图形设备依赖：与原始顺序扫描对照并验证并发快照生命周期。
target("render_lookup_test")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_files("tools/render_lookup_test/main.cpp", "src/core/item/Cit.cpp")
    add_includedirs("src")
