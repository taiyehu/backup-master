#include "file_fixture.h"
#include "core/operations/backup/backup_service.h"

namespace bm::test {

TEST_F(FileFixture, FilterSixClassesAndDependencies) {
    auto folder = root + "/sub";
    fs.createDirectory(folder);
    put(folder + "/a.txt", "abc");
    put(folder + "/b.txt", "ab");
    put(root + "/skip.txt", "abc");
    auto alias = std::filesystem::u8path(root + "/z");
    std::filesystem::create_hard_link(std::filesystem::u8path(folder + "/a.txt"), alias);
    ASSERT_TRUE(CreateSymbolicLinkW(std::filesystem::u8path(root + "/zz").c_str(), L"z",
                                   SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
    CancelToken cancel;
    ProgressReporter progress;
    auto entries = DirectoryScanner{}.scan(root, cancel, progress);
    ASSERT_EQ(entries.size(), 6u);
    FilterCriteria c;
    c.paths = {"SUB", "skip.txt"};
    c.excludedPaths = {"skip.txt"};
    c.types = {FilterFileType::REGULAR};
    c.names = {"*.bin", "?.TXT"};
    c.after = c.before = entries[2].entry.metadata->lastWriteTime;
    c.minSize = c.maxSize = 3;
    c.users = {entries[2].entry.metadata->ownerSid};
    auto filter = [&] { return FilterEngine{}.apply(entries, c, root, cancel).indices; };
    EXPECT_EQ(filter(), (std::vector<size_t>{1, 2}));
    c.users = {"S-1-0-0"};
    EXPECT_THROW(filter(), Error);
    c = {};
    c.names = {"zz"};
    EXPECT_EQ(filter(), (std::vector<size_t>{4, 5}));
    c.excludedPaths = {"sub"};
    EXPECT_EQ(filter(), (std::vector<size_t>{4, 5}));
    c.types = {FilterFileType::HARDLINK};
    c.names.clear();
    c.minSize = c.maxSize = 3;
    EXPECT_EQ(filter(), (std::vector<size_t>{4}));
    c = {};
    c.names = {"zz"};
    c.excludedPaths = {"z"};
    try {
        filter();
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::CONFLICT);
    }
    c = {};
    c.minSize = 5;
    c.maxSize = 4;
    EXPECT_THROW(filter(), Error);
}

TEST_F(FileFixture, FilterEmptyPreservesArchive) {
    auto src = root + "/src";
    fs.createDirectory(src);
    put(src + "/file", "ok");
    BackupOptions options{src, root + "/saved", OverwritePolicy::REPLACE};
    options.filter.names = {"*.jpg"};
    put(options.archivePath, "unchanged");
    ArchiveFactory factory;
    TaskCoordinator tasks;
    CancelToken cancel;
    ProgressReporter progress;
    try {
        BackupService(tasks, factory).backup(options, progress, cancel);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::FILTER_EMPTY);
    }
    EXPECT_EQ(get(options.archivePath), "unchanged");
    EXPECT_EQ(fs.enumerate(root).size(), 2u);
}

} // namespace bm::test
