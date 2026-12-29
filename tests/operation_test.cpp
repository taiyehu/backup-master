#include "file_fixture.h"
#include "core/operations/backup/backup_service.h"
#include "core/operations/restore/restore_service.h"

namespace bm::test {

class Operation : public FileFixture {
protected:
    ArchiveFactory factory;
    TaskCoordinator tasks;
    CancelToken cancel;
    ProgressReporter progress;
};

TEST_F(Operation, DestinationConflictsAndBoundaries) {
    fs.createDirectory(root + "/empty");
    PathValidator::checkPathConflicts(root + "/empty");
    PathValidator::checkPathConflicts(root + "/missing/new");
    EXPECT_THROW(PathValidator::checkPathConflicts(root), Error);
    junction(root + "/alias", root + "\\empty");
    EXPECT_THROW(PathValidator::checkPathConflicts(root + "/alias/new"), Error);
    EXPECT_THROW(PathValidator::checkDestinationBoundary(root, "alias/file"), Error);
    EXPECT_THROW(PathValidator::checkDestinationBoundary(root, "../outside"), Error);
    EXPECT_TRUE(PathValidator::within(L"C:\\A", L"c:\\a\\child"));
    EXPECT_FALSE(PathValidator::within(L"C:\\A", L"C:\\AB"));
}

TEST_F(Operation, SlotAndStableSource) {
    {
        detail::BackupSlot slot(tasks);
        EXPECT_THROW({ detail::BackupSlot other(tasks); }, Error);
    }
    detail::BackupSlot next(tasks);
    put(root + "/a", "abc");
    auto entries = DirectoryScanner{}.scan(root, cancel, progress);
    auto writer = factory.createWriter(fs.createWrite(root + "/temp"));
    bool locked = false;
    ProgressReporter probing([&](Phase phase, auto done, auto, auto) {
        if (!locked && phase == Phase::WRITE && done == 3) {
            auto raw = CreateFileW(std::filesystem::u8path(root + "/a").c_str(), GENERIC_WRITE,
                FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (raw != INVALID_HANDLE_VALUE) CloseHandle(raw);
            else locked = GetLastError() == ERROR_SHARING_VIOLATION;
        }
    });
    EXPECT_EQ(detail::writeEntries(entries, *writer, probing, cancel), 3u);
    EXPECT_TRUE(locked);
    writer->finish(cancel);
}

TEST_F(Operation, BackupPolicyAndCleanup) {
    BackupService service(tasks, factory);
    BackupOptions options{root + "/src", root + "/old.bkm", OverwritePolicy::FAIL};
    fs.createDirectory(options.sourceRoot);
    put(options.sourceRoot + "/file", "content");
    put(options.archivePath, "old");
    EXPECT_THROW(service.backup(options, progress, cancel), Error);
    options.overwrite = OverwritePolicy::REPLACE;
    ProgressReporter stop([&](Phase phase, auto, auto, auto) {
        if (phase == Phase::WRITE) cancel.request();
    });
    EXPECT_THROW(service.backup(options, stop, cancel), Error);
    EXPECT_EQ(get(options.archivePath), "old");
    EXPECT_EQ(fs.enumerate(root).size(), 2u);
    CancelToken active;
    EXPECT_EQ(service.backup(options, progress, active).dataBytes, 7u);
    EXPECT_EQ(get(options.archivePath).substr(0, 4), "BKMA");
    options.overwrite = OverwritePolicy::UNIQUE;
    EXPECT_NE(service.backup(options, progress, active).archivePath, fs.absolutePath(options.archivePath));
    options.archivePath = options.sourceRoot + "/bad";
    EXPECT_THROW(service.backup(options, progress, active), Error);
    EXPECT_FALSE(fs.exists(options.archivePath));
}

TEST_F(Operation, PlanDependencies) {
    RestorePlanner planner(fs.absolutePath(root));
    ArchiveEntry a, b;
    a.path = "a";
    b.path = "b";
    b.type = EntryType::HARDLINK;
    b.linkTarget = "a";
    EXPECT_EQ(planner.buildPlan({a, b}).links.size(), 1u);
    EXPECT_THROW(planner.buildPlan({b}), Error);
    a.type = EntryType::DIRECTORY;
    EXPECT_THROW(planner.buildPlan({a, b}), Error);
    a.type = b.type = EntryType::SYMLINK;
    a.linkTarget = "b";
    EXPECT_THROW(planner.buildPlan({a, b}), Error);
    EXPECT_THROW(planner.buildPlan({a}), Error);
    a.linkTarget = "../outside";
    EXPECT_EQ(planner.buildPlan({a, b}).links.size(), 2u);
}

TEST_F(Operation, TwoPassRestoreAndReadOnlyPreflight) {
    auto src = root + "/src", archive = root + "/a.bkm", dest = root + "/new/dest";
    fs.createDirectory(src);
    fs.createDirectory(src + "/空目录");
    put(src + "/empty", "");
    auto bytes = std::string(150000, '\0') + "end";
    put(src + "/data", bytes);
    BackupService(tasks, factory).backup({src, archive}, progress, cancel);
    RestoreService service(factory);
    auto result = service.restore({archive, dest}, progress, cancel);
    EXPECT_EQ(result.files, 2u);
    EXPECT_EQ(result.directories, 1u);
    EXPECT_EQ(fs.enumerate(dest), fs.enumerate(src));
    EXPECT_TRUE(fs.enumerate(dest + "/空目录").empty());
    EXPECT_EQ(get(dest + "/data"), bytes);
    EXPECT_EQ(fs.fileInfo(dest + "/empty").size, 0u);
    auto broken = get(archive);
    broken.back() ^= 1;
    put(archive, broken);
    EXPECT_THROW(service.restore({archive, root + "/absent"}, progress, cancel), Error);
    EXPECT_FALSE(fs.exists(root + "/absent"));
}

TEST_F(Operation, RollbackKeepsRootAndOriginalError) {
    auto src = root + "/src", archive = root + "/a.bkm", dest = root + "/dest";
    fs.createDirectory(src);
    fs.createDirectory(dest);
    put(src + "/a", "one");
    put(src + "/b", "two");
    BackupService(tasks, factory).backup({src, archive}, progress, cancel);
    RestoreService service(factory);
    FileHandle busy;
    ProgressReporter stop([&](Phase phase, auto done, auto, auto) {
        if (phase == Phase::RESTORE && done == 6 && !busy) {
            busy = fs.openRead(dest + "/a");
            cancel.request();
        }
    });
    try {
        service.restore({archive, dest}, stop, cancel);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::CANCELLED);
    }
    ASSERT_EQ(service.rollbackReport().size(), 1u);
    EXPECT_EQ(fs.absolutePath(service.rollbackReport()[0].path), fs.absolutePath(dest + "/a"));
    EXPECT_FALSE(service.rollbackReport()[0].reason.empty());
    EXPECT_FALSE(fs.exists(dest + "/b"));
    busy.reset();
    fs.remove(dest + "/a");
    for (auto target : {dest, root + "/new/nested"}) {
        CancelToken active;
        ProgressReporter fail([&](Phase phase, auto done, auto, auto) {
            if (phase == Phase::RESTORE && done) throw Error(ErrorCode::IO, "模拟写入失败");
        });
        EXPECT_THROW(service.restore({archive, target}, fail, active), Error);
        EXPECT_TRUE(service.rollbackReport().empty());
    }
    EXPECT_TRUE(fs.enumerate(dest).empty());
    EXPECT_FALSE(fs.exists(root + "/new"));
}

TEST_F(Operation, RollbackPreservesReplacement) {
    auto src = root + "/src", archive = root + "/backup", dest = root + "/dest";
    fs.createDirectory(src);
    fs.createDirectory(dest);
    put(src + "/a", "one");
    put(src + "/b", "two");
    BackupService(tasks, factory).backup({src, archive}, progress, cancel);
    ProgressReporter replace([&](Phase phase, auto done, auto, auto) {
        if (phase == Phase::RESTORE && done == 6 && !cancel.isCancelled()) {
            std::filesystem::rename(std::filesystem::u8path(dest + "/a"),
                                    std::filesystem::u8path(root + "/moved"));
            put(dest + "/a", "external");
            cancel.request();
        }
    });
    RestoreService service(factory);
    EXPECT_THROW(service.restore({archive, dest}, replace, cancel), Error);
    EXPECT_EQ(get(dest + "/a"), "external");
    EXPECT_FALSE(fs.exists(dest + "/b"));
    EXPECT_EQ(service.rollbackReport().size(), 1u);
}

TEST_F(Operation, LockedArchiveAcrossBothPasses) {
    auto src = root + "/src", archive = root + "/archive", dest = root + "/dest";
    fs.createDirectory(src);
    put(src + "/a", "abc");
    BackupService(tasks, factory).backup({src, archive}, progress, cancel);
    bool verified = false, writing = false;
    ProgressReporter probe([&](Phase phase, auto done, auto, auto) {
        if (phase != Phase::VERIFY && phase != Phase::RESTORE) return;
        if (phase == Phase::VERIFY) {
            verified = true;
            EXPECT_FALSE(fs.exists(dest));
        } else if (!done) {
            writing = true;
        }
        auto raw = CreateFileW(std::filesystem::u8path(archive).c_str(), GENERIC_WRITE | DELETE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        auto code = GetLastError();
        if (raw != INVALID_HANDLE_VALUE) CloseHandle(raw);
        EXPECT_EQ(raw, INVALID_HANDLE_VALUE);
        EXPECT_EQ(code, ERROR_SHARING_VIOLATION);
    });
    RestoreService(factory).restore({archive, dest}, probe, cancel);
    EXPECT_TRUE(verified);
    EXPECT_TRUE(writing);
    EXPECT_EQ(get(dest + "/a"), "abc");
    fs.remove(archive);
}

TEST_F(Operation, LinkRoundTripAndCleanupPartialBackup) {
    auto src = root + "/src", archive = root + "/archive";
    fs.createDirectory(src);
    fs.createDirectory(root + "/outside");
    junction(src + "/alias", fs.absolutePath(root + "/outside"));
    BackupService service(tasks, factory);
    service.backup({src, archive}, progress, cancel);
    auto dest = root + "/restored";
    auto result = RestoreService(factory).restore({archive, dest}, progress, cancel);
    EXPECT_EQ(result.links, 1u);
    auto info = fs.fileInfo(dest + "/alias");
    EXPECT_TRUE(info.junction);
    EXPECT_EQ(info.linkTarget, fs.absolutePath(root + "/outside"));
    fs.remove(dest + "/alias");
    fs.remove(dest);
    fs.remove(archive);
    fs.remove(src + "/alias");
    put(src + "/a", "abc");
    put(src + "/b", "def");
    put(archive, "previous");
    ProgressReporter stop([&](Phase phase, auto done, auto, auto) {
        if (phase == Phase::WRITE && done) cancel.request();
    });
    EXPECT_THROW(service.backup({src, archive, OverwritePolicy::REPLACE}, stop, cancel), Error);
    EXPECT_EQ(get(archive), "previous");
    EXPECT_EQ(fs.enumerate(root).size(), 3u);
    EXPECT_EQ(get(src + "/b"), "def");
}

TEST_F(Operation, HardAndSymbolicLinksPreserveIdentityAndTarget) {
    auto src = root + "/src", archive = root + "/links.bkm", dest = root + "/dest";
    fs.createDirectory(src);
    put(src + "/a", "original");
    std::filesystem::create_hard_link(std::filesystem::u8path(src + "/a"), std::filesystem::u8path(src + "/b"));
    ASSERT_TRUE(CreateSymbolicLinkW(std::filesystem::u8path(src + "/c").c_str(), L"a",
                                    SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) << GetLastError();
    BackupService(tasks, factory).backup({src, archive}, progress, cancel);
    auto result = RestoreService(factory).restore({archive, dest}, progress, cancel);
    EXPECT_EQ(result.links, 2u);
    EXPECT_EQ(fs.fileInfo(dest + "/a").id, fs.fileInfo(dest + "/b").id);
    EXPECT_EQ(fs.fileInfo(dest + "/c").linkTarget, "a");
    put(dest + "/a", "updated");
    EXPECT_EQ(get(dest + "/b"), "updated");
    EXPECT_EQ(get(dest + "/c"), "updated");
    EXPECT_EQ(get(src + "/a"), "original");
}

TEST_F(Operation, UnsupportedTypeRejectedBeforeRestore) {
    auto path = root + "/unsupported.bkm";
    auto writer = factory.createWriter(fs.createWrite(path));
    ArchiveEntry e;
    e.path = "pipe";
    e.type = EntryType::PIPE;
    writer->writeEntry(e, nullptr, cancel);
    writer->finish(cancel);
    try {
        RestoreService(factory).restore({path, root + "/dest"}, progress, cancel);
        FAIL();
    } catch (const Error& error) {
        EXPECT_EQ(error.code(), ErrorCode::UNSUPPORTED);
    }
    EXPECT_FALSE(fs.exists(root + "/dest"));
}

} // namespace bm::test
