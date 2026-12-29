#pragma once

#include "core/filesystem/file_system_adapter.h"
#include "core/common/path_validator.h"

namespace bm {

// 持有已经存在的祖先目录，防止检查和创建子项之间目录被改名或移走。
std::vector<FileHandle> lockAncestors(const std::string& path, bool allowMissing = false);

} // namespace bm
