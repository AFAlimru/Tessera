// 映射表数据根路径解析（Java→Bedrock 方块名/状态表）。
//
// 2026-11-25 起表归 **StructGen**（结构数据层；docs/MAPPING.md §2）：`mods/StructGen/data/blockmap/`。
// StructGen 是表的所有者，Rupina 只是消费者，但仍要能跑「只有 Rupina、没有 StructGen 工作区」的旧形态 ——
// 所以候选顺序固定为：
//   ① 环境变量 STRUCTGEN_BLOCKMAP_DIR（测试/CI；给了就必须可读，读不到不当成"没设置"）
//   ② mods/StructGen/data/blockmap（工作区形态）
//   ③ mods/Rupina/packs/structures（迁移前的旧布局，只读兜底）
//   ④ packs/structures（部署形态兜底）
// 判据是「该目录下有 blockmap.json」——只有目录不算命中，避免命中一个空目录后所有方块都变成未映射。
#pragma once

#include <filesystem>
#include <string>

namespace rupina::structures {

// 第一个含 blockmap.json 的候选目录；都没有 = 空路径（调用方按 H4 降级：只写方块名、不写状态）。
std::filesystem::path blockmapDir();

// 覆盖数据根（任意插件部署形态：把自己的 data/blockmap 路径传进来）。
// 传空路径 = 清除覆盖，回到「环境变量 → 工作区候选」的默认顺序。
// 注意：覆盖路径不会被存在性检查掉——调用方会拿到原样路径，加载失败时错误信息里带它。
void setBlockmapDir(std::filesystem::path dir);

// 版本档（Java 源版本 / Bedrock 目标版本；profiles.json 的 key）。空串 = 用环境变量
// STRUCTGEN_PROFILE，再空 = 默认档（旧根目录）。档目录由 profiles.json 的 root 指定。
void setBlockmapProfile(std::string name);
std::string blockmapProfile();

// 同 blockmapDir()，但把命中的候选写成一条日志（只在子系统的首次初始化时调用一次）。
std::filesystem::path blockmapDirLogged(char const* tag);

} // namespace rupina::structures
