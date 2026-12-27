#pragma once
#include "core/java/JavaPack.h"

namespace tessera::java {
// 菜单自己的尺寸预检；不限制普通材质的烘焙分辨率。
std::optional<Image> decodeMenuPng(std::string const& bytes);
}
