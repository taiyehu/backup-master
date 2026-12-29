#pragma once

#include "error.h"
#include <windows.h>
#include <map>
#include <string_view>

namespace bm {

struct WindowsLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

class PathValidator {
public:
    static std::wstring decode(std::string_view text) {
        if (text.empty() || text.size() > 131068 || text.find('\0') != text.npos) {
            throw Error(ErrorCode::FORMAT, "文本长度或内容无效");
        }
        std::wstring wide(text.size(), 0);
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                    int(text.size()), wide.data(), int(wide.size()));
        if (!n) {
            throw Error(ErrorCode::FORMAT, "UTF-8 编码无效");
        }
        wide.resize(n);
        return wide;
    }

    static std::wstring validateRelativePath(const std::string& path);
    static std::string checkDestinationBoundary(const std::string& root, const std::string& path);
    static void checkPathConflicts(const std::string& root);
    static bool within(std::wstring_view root, std::wstring_view path);

    void insert(const std::string& path, bool directory);

private:
    std::map<std::wstring, bool, WindowsLess> paths;
};

} // namespace bm
