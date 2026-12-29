#pragma once

#include "core/filesystem/file_system_adapter.h"
#include "core/common/error.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <winioctl.h>

namespace bm::test {

class FileFixture : public ::testing::Test {
protected:
    FileSystemAdapter fs;
    std::string root;

    void SetUp() override {
        const auto path = std::filesystem::temp_directory_path() /
            std::filesystem::u8path("备份测试-" + std::to_string(GetCurrentProcessId()) +
                                    "-" + std::to_string(GetTickCount64()));
        ASSERT_TRUE(std::filesystem::create_directory(path));
        root = path.u8string();
    }

    void TearDown() override {
        if (!root.empty()) {
            std::error_code error;
            std::filesystem::remove_all(std::filesystem::u8path(root), error);
            EXPECT_FALSE(error) << error.message();
        }
    }

    static void put(const std::string& path, const std::string& content) {
        std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
        out << content;
        out.close();
        ASSERT_TRUE(out);
    }

    static std::string get(const std::string& path) {
        std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    // 测试目录联接不要求符号链接特权。
    void junction(const std::string& path, const std::string& target) {
        fs.createDirectory(path);
        auto link = std::filesystem::u8path(path);
        HANDLE raw = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        ASSERT_NE(raw, INVALID_HANDLE_VALUE);
        FileHandle handle(raw);
        const auto name = std::filesystem::u8path(target).wstring();
        const auto substitute = L"\\??\\" + name;
        struct {
            DWORD tag;
            WORD size, reserved, offset, length, printOffset, printLength;
            wchar_t names[2048];
        } data{};
        ASSERT_LT(name.size() + substitute.size() + 2, std::size(data.names));
        data.tag = IO_REPARSE_TAG_MOUNT_POINT;
        data.length = static_cast<WORD>(substitute.size() * 2);
        data.printOffset = data.length + 2;
        data.printLength = static_cast<WORD>(name.size() * 2);
        data.size = 8 + data.printOffset + data.printLength + 2;
        std::copy(substitute.begin(), substitute.end(), data.names);
        std::copy(name.begin(), name.end(), data.names + substitute.size() + 1);
        DWORD bytes{};
        ASSERT_TRUE(DeviceIoControl(raw, FSCTL_SET_REPARSE_POINT, &data, data.size + 8,
                                    nullptr, 0, &bytes, nullptr)) << GetLastError();
    }
};

} // namespace bm::test
