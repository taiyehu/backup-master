#include "core/operations/backup/directory_scanner.h"
#include "file_fixture.h"

namespace bm::test {

TEST(Scanner, SymbolicLinkPreservesRelativeTarget) {
    // Windows SYMLINK 记录，含相对标志及两个 UTF-16 名称。
    const unsigned char data[] = {
        0x0c, 0, 0, 0xa0, 20, 0, 0, 0,
        0, 0, 4, 0, 4, 0, 4, 0, 1, 0, 0, 0,
        '.', 0, '.', 0, '.', 0, '.', 0
    };
    FileInfo info;
    info.directoryLink = true;
    decodeLink(data, sizeof(data), "link", info);
    EXPECT_EQ(info.type, EntryType::SYMLINK);
    EXPECT_FALSE(info.junction);
    EXPECT_EQ(info.linkTarget, "..");
    EXPECT_THROW(decodeLink(data, sizeof(data) - 1, "link", info), Error);
}

TEST(Scanner, RejectVolumeMountEvenWithDriveDisplayName) {
    struct {
        DWORD tag;
        WORD size, reserved, offset, length, printOffset, printLength;
        wchar_t names[128];
    } record{};
    record.tag = IO_REPARSE_TAG_MOUNT_POINT;
    std::wstring actual = L"\\??\\Volume{01020304-0000-0000-0000-000000000000}\\";
    std::wstring display = L"C:\\folder";
    record.length = WORD(actual.size() * 2);
    record.printOffset = record.length + 2;
    record.printLength = WORD(display.size() * 2);
    record.size = 8 + record.printOffset + record.printLength + 2;
    std::copy(actual.begin(), actual.end(), record.names);
    std::copy(display.begin(), display.end(), record.names + actual.size() + 1);
    FileInfo info;
    info.directoryLink = true;
    auto decode = [&] { decodeLink(reinterpret_cast<const unsigned char*>(&record), sizeof(record), "mount", info); };
    try {
        decode();
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::UNSUPPORTED);
    }
    record.tag = 0x80000023;
    EXPECT_THROW(decode(), Error);
}

TEST_F(FileFixture, DirectorySymlinkDoesNotTraverseTarget) {
    const auto link = root + "/link";
    const auto name = std::filesystem::u8path(link);
    if (!CreateSymbolicLinkW(name.c_str(), L".", SYMBOLIC_LINK_FLAG_DIRECTORY |
                             SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        const auto code = GetLastError();
        if (code == ERROR_PRIVILEGE_NOT_HELD) {
            GTEST_SKIP() << "Windows 1314: 当前账户无法创建符号链接";
        }
        FAIL() << code;
    }
    CancelToken cancel;
    ProgressReporter progress;
    auto items = DirectoryScanner{}.scan(root, cancel, progress);
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items.front().entry.type, EntryType::SYMLINK);
    EXPECT_EQ(items.front().entry.linkTarget, ".");
    EXPECT_TRUE(items.front().entry.directoryLink);
    EXPECT_FALSE(items.front().entry.junction);
    fs.remove(link);
    EXPECT_TRUE(fs.enumerate(root).empty());
}

TEST_F(FileFixture, OrdinalPreorderAndLinks) {
    fs.createDirectory(root + "/a");
    fs.createDirectory(root + "/a/空");
    put(root + "/a/first", "12345");
    put(root + "/Z", "z");
    std::filesystem::create_hard_link(std::filesystem::u8path(root + "/a/first"),
                                      std::filesystem::u8path(root + "/b"));
    ASSERT_NO_FATAL_FAILURE(junction(root + "/c", root));
    CancelToken cancel;
    ProgressReporter progress;
    auto items = DirectoryScanner{}.scan(root, cancel, progress);
    std::vector<std::string> paths;
    for (const auto& item : items) {
        paths.push_back(item.entry.path);
        EXPECT_EQ(item.diskPath, root + "/" + item.entry.path);
    }
    ASSERT_EQ(paths, (std::vector<std::string>{"Z", "a", "a/first", "a/空", "b", "c"}));
    EXPECT_EQ(items[2].entry.type, EntryType::REGULAR);
    EXPECT_EQ(items[2].entry.dataLen, 5u);
    EXPECT_EQ(items[3].entry.type, EntryType::DIRECTORY);
    EXPECT_EQ(items[4].entry.type, EntryType::REGULAR);
    EXPECT_EQ(items[4].id, items[2].id);
    EXPECT_EQ(items[4].linkCount, 2u);
    EXPECT_EQ(items[4].entry.dataLen, 5u);
    EXPECT_TRUE(items[4].entry.metadata);
    EXPECT_EQ(items[5].entry.type, EntryType::SYMLINK);
    EXPECT_TRUE(items[5].entry.junction);
    EXPECT_TRUE(items[5].entry.directoryLink);
    EXPECT_EQ(items[5].entry.linkTarget, root);
    fs.remove(root + "/c");
}

TEST_F(FileFixture, InaccessibleEntryReportsPath) {
    const auto path = root + "/locked";
    auto handle = fs.createWrite(path);
    CancelToken cancel;
    ProgressReporter progress;
    try {
        DirectoryScanner{}.scan(root, cancel, progress);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.object(), path);
        EXPECT_EQ(e.code(), ErrorCode::CONFLICT);
    }
}

TEST_F(FileFixture, CancelDuringScanAndEmptyRoot) {
    CancelToken token;
    ProgressReporter empty;
    DirectoryScanner scanner;
    EXPECT_TRUE(scanner.scan(root, token, empty).empty());
    put(root + "/item", "1");
    auto now = ProgressReporter::Clock::time_point{};
    ProgressReporter progress([&](Phase phase, auto, auto, auto path) {
        EXPECT_EQ(phase, Phase::SCAN);
        if (path == "item") {
            token.request();
        }
    }, [&] { return now += std::chrono::milliseconds(100); });
    try {
        scanner.scan(root, token, progress);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::CANCELLED);
    }
    EXPECT_THROW(scanner.scan(root, token, empty), Error);
}

} // namespace bm::test
