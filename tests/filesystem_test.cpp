#include "file_fixture.h"
#include "core/task/progress.h"
#include <thread>

namespace bm::test {

TEST_F(FileFixture, PublishRetriesUntilChildIsReleased) {
    const auto stage = root + "/stage", target = root + "/result";
    fs.createDirectory(stage);
    put(stage + "/file", "payload");
    const auto id = fs.fileInfo(stage).id;
    auto held = fs.openRead(stage + "/file");
    std::thread release([&] { Sleep(120); held.reset(); });
    EXPECT_NO_THROW(fs.publish(stage, id, target, CancelToken{}));
    release.join();
    EXPECT_EQ(get(target + "/file"), "payload");
    EXPECT_FALSE(fs.exists(stage));
}

TEST_F(FileFixture, PublishCanCancelWhileChildIsOpen) {
    const auto stage = root + "/stage", target = root + "/result";
    fs.createDirectory(stage);
    put(stage + "/file", "payload");
    const auto id = fs.fileInfo(stage).id;
    auto held = fs.openRead(stage + "/file");
    CancelToken cancel;
    std::thread stop([&] { Sleep(80); cancel.request(); });
    try {
        fs.publish(stage, id, target, cancel);
        ADD_FAILURE() << "Unexpected publish";
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::CANCELLED);
    }
    stop.join();
    EXPECT_FALSE(fs.exists(target));
    EXPECT_TRUE(fs.exists(stage));
}

TEST_F(FileFixture, PublishPreservesNewTargetDuringRetry) {
    const auto stage = root + "/stage", target = root + "/result";
    fs.createDirectory(stage);
    put(stage + "/file", "payload");
    const auto id = fs.fileInfo(stage).id;
    auto held = fs.openRead(stage + "/file");
    std::thread competing([&] { Sleep(80); put(target, "keep"); held.reset(); });
    EXPECT_THROW(fs.publish(stage, id, target, CancelToken{}), Error);
    competing.join();
    EXPECT_EQ(get(target), "keep");
    EXPECT_EQ(get(stage + "/file"), "payload");
}

TEST_F(FileFixture, UnicodeStableIdentityAndSharing) {
    const auto path = root + "/文件😀.txt";
    put(path, "abc");
    auto first = fs.fileInfo(path);
    EXPECT_EQ(first.size, 3u);
    EXPECT_EQ(first.type, EntryType::REGULAR);
    auto handle = fs.openRead(path);
    EXPECT_EQ(fs.fileInfo(path).id, first.id);
    EXPECT_NO_THROW(fs.openRead(path));
    EXPECT_THROW(fs.remove(path), Error);
    auto name = std::filesystem::u8path(path);
    EXPECT_EQ(CreateFileW(name.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, 0, nullptr), INVALID_HANDLE_VALUE);
    handle.reset();
    fs.remove(path);
    auto writer = fs.createWrite(path);
    try {
        fs.openRead(path);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::CONFLICT);
        EXPECT_EQ(e.object(), path);
    }
    EXPECT_THROW(fs.createWrite(path), Error);
}

TEST_F(FileFixture, LongPathAndInvalidInput) {
    std::vector<std::string> paths{root};
    for (int i = 0; i < 4; ++i) {
        paths.push_back(paths.back() + "/" + std::string(80, 'x'));
        fs.createDirectory(paths.back());
    }
    auto file = paths.back() + "/中文";
    fs.createWrite(file);
    EXPECT_EQ(fs.enumerate(paths.back()), std::vector<std::string>{"中文"});
    fs.remove(file);
    while (paths.size() > 1) {
        fs.remove(paths.back());
        paths.pop_back();
    }
    EXPECT_THROW(fs.createWrite(""), Error);
    EXPECT_THROW(fs.fileInfo(std::string("a\0b", 3)), Error);
}

TEST_F(FileFixture, AtomicCommitAndFailurePreserveContent) {
    const auto target = root + "/备份.bkm";
    const auto temp = root + "/备份.tmp";
    put(target, "old");
    put(temp, "new");
    try {
        fs.commitArchive(temp, target, OverwritePolicy::FAIL);
        FAIL();
    } catch (const Error& error) {
        EXPECT_EQ(error.code(), ErrorCode::CONFLICT);
    }
    {
        auto locked = fs.openRead(target);
        EXPECT_THROW(fs.commitArchive(temp, target, OverwritePolicy::REPLACE), Error);
    }
    EXPECT_EQ(get(target), "old");
    EXPECT_EQ(get(temp), "new");
    auto unique = fs.commitArchive(temp, target, OverwritePolicy::UNIQUE);
    EXPECT_NE(unique, target);
    EXPECT_EQ(get(unique), "new");
    EXPECT_EQ(get(target), "old");
    EXPECT_EQ(fs.commitArchive(unique, target, OverwritePolicy::REPLACE), target);
    EXPECT_EQ(get(target), "new");
    EXPECT_THROW(fs.fileInfo(unique), Error);
}

TEST_F(FileFixture, RemovingJunctionLeavesTarget) {
    const auto link = root + "/联接";
    const auto target = root + "\\目录";
    fs.createDirectory(target);
    put(target + "/file", "kept");
    ASSERT_NO_FATAL_FAILURE(junction(link, target));
    auto info = fs.fileInfo(link);
    EXPECT_TRUE(info.junction);
    EXPECT_TRUE(info.directoryLink);
    EXPECT_EQ(info.linkTarget, target);
    EXPECT_THROW(fs.enumerate(link), Error);
    fs.remove(link);
    EXPECT_EQ(get(target + "/file"), "kept");
}

} // namespace bm::test
