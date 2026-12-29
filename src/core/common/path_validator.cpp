#include "path_validator.h"

namespace bm {

namespace {
bool reserved(std::wstring_view part) {
    auto name = part.substr(0, part.find(L'.'));
    while (!name.empty() && name.back() == L' ') {
        name.remove_suffix(1);
    }
    auto matches = [&](const wchar_t* word) {
        return CompareStringOrdinal(name.data(), int(name.size()), word, -1, TRUE) == CSTR_EQUAL;
    };
    if (name.size() == 4 && std::wstring_view(L"123456789¹²³").find(name.back()) != name.npos) {
        name.remove_suffix(1);
        return matches(L"COM") || matches(L"LPT");
    }
    return matches(L"CON") || matches(L"PRN") || matches(L"AUX") || matches(L"NUL") ||
           matches(L"CONIN$") || matches(L"CONOUT$");
}
}

std::wstring PathValidator::validateRelativePath(const std::string& path) {
    auto wide = decode(path);
    if (path.size() > 65535 || wide.find_first_of(L"\\:*?\"<>|") != wide.npos ||
        wide.find(L'\x7f') != wide.npos) {
        throw Error(ErrorCode::FORMAT, "非法归档路径", path);
    }
    for (auto c : wide) {
        if (c < 32) {
            throw Error(ErrorCode::FORMAT, "路径含控制字符");
        }
    }
    size_t pos = 0;
    for (;;) {
        auto end = wide.find(L'/', pos);
        auto part = std::wstring_view(wide).substr(pos, end - pos);
        if (part.empty() || part.back() == L'.' || part.back() == L' ' || reserved(part)) {
            throw Error(ErrorCode::FORMAT, "非法路径分量", path);
        }
        if (end == wide.npos) {
            return wide;
        }
        pos = end + 1;
    }
}

void PathValidator::insert(const std::string& path, bool directory) {
    auto key = validateRelativePath(path);
    auto split = key.rfind(L'/');
    if (split != key.npos) {
        auto parent = paths.find(key.substr(0, split));
        if (parent == paths.end() || !parent->second) {
            throw Error(ErrorCode::FORMAT, "父目录缺失或类型错误", path);
        }
    }
    if (!paths.emplace(std::move(key), directory).second) {
        throw Error(ErrorCode::FORMAT, "归档路径重复", path);
    }
}

} // namespace bm
