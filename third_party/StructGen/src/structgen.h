// 结构解析、映射和规划的公共接口。
// 使用方须与本库采用相同的 C++ 工具链和运行库。
// structgen 是历史命名空间 rupina::structures 的别名，不依赖 Rupina。
#pragma once

#include "structures/BiomeIds.h"
#include "structures/BlockMap.h"
#include "structures/BlockmapPaths.h"
#include "structures/Log.h"
#include "structures/ObservedStates.h"
#include "structures/StructureCache.h"
#include "structures/StructureCatalog.h"
#include "structures/StructureDef.h"
#include "structures/StructureJigsaw.h"
#include "structures/StructureJigsawAssemble.h"
#include "structures/StructurePackLoader.h"
#include "structures/StructurePlan.h"
#include "structures/StructurePlanner.h"
#include "structures/StructureSlicer.h"
#include "structures/StructureTemplate.h"
#include "structures/StructureVanilla.h"

namespace structgen = rupina::structures;
