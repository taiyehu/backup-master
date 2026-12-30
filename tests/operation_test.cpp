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

TEST_F(Operation, StorageReceivesSelectedEntriesWithoutArchivePath) {
    struct Storage final : IBackupStorage {
        FileHandle prepare(BackupOptions&, const FileInfo&) const override { return {}; }
        BackupResult save(const BackupOptions&, const std::vector<ScannedEntry>& entries,
                          ProgressReporter&, const CancelToken&) const override {
            EXPECT_EQ(entries.size(), 2u);
            EXPECT_EQ(entries.at(1).entry.path, "input/a");
            throw Error(ErrorCode::IO, "模拟存储失败");
        }
    };
    auto src = root + "/input";
    fs.createDirectory(src);
    put(src + "/a", "a");
    put(src + "/b", "b");
    BackupOptions options{src, {}};
    options.filter.excludedPaths.push_back("b");
    BackupService service(tasks, std::make_shared<Storage>());
    try {
        service.backup(options, progress, cancel);
        FAIL();
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "模拟存储失败");
    }
    EXPECT_NO_THROW({ detail::BackupSlot available(tasks); });
}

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

TEST_F(Operation, SingleFileAndSourceProtection) {
    BackupService service(tasks, factory);
    auto input = root + "/文档.bin";
    put(input, std::string("a\0b", 3));
    auto busy = fs.createWrite(root + "/unrelated");
    auto alias = root + "/alias";
    std::filesystem::create_hard_link(std::filesystem::u8path(input), std::filesystem::u8path(alias));
    for (auto target : {input, alias}) {
        EXPECT_THROW(service.backup({input, target, OverwritePolicy::REPLACE}, progress, cancel), Error);
        EXPECT_EQ(get(target), std::string("a\0b", 3));
    }
    BackupOptions options{input, root + "/file.bkm"};
    options.filter.names = {"*"};
    EXPECT_THROW(service.backup(options, progress, cancel), Error);
    options.filter = {};
    auto saved = service.backup(options, progress, cancel);
    EXPECT_EQ(saved.entryCount, 1u);
    auto dest = root + "/dest";
    fs.createDirectory(dest);
    put(dest + "/existing", "keep");
    auto before = fs.fileInfo(dest + "/existing").id;
    auto result = RestoreService(factory).restore({saved.archivePath, dest}, progress, cancel);
    EXPECT_EQ(result.actualPath, fs.absolutePath(dest + "/文档.bin"));
    EXPECT_EQ(get(result.actualPath), get(input));
    EXPECT_EQ(get(dest + "/existing"), "keep");
    EXPECT_EQ(fs.fileInfo(dest + "/existing").id, before);
    EXPECT_EQ(fs.enumerate(dest).size(), 2u);
}

TEST_F(Operation, EmptySubjectAndConcurrentConflict) {
    BackupService service(tasks, factory);
    auto source = root + "/empty", dest = root + "/out";
    fs.createDirectory(source);
    BackupOptions options{source, root + "/test.bkm"};
    options.filter.names = {"missing"};
    try {
        service.backup(options, progress, cancel);
        FAIL();
    } catch (const Error& e) { EXPECT_EQ(e.code(), ErrorCode::FILTER_EMPTY); }
    EXPECT_FALSE(fs.exists(options.archivePath));
    options.filter = {};
    auto saved = service.backup(options, progress, cancel);
    EXPECT_EQ(saved.entryCount, 1u);
    RestoreService restore(factory);
    fs.createDirectory(dest);
    bool injected = false;
    ProgressReporter race([&](Phase phase, auto, auto, auto) {
        if (phase == Phase::RESTORE && !injected) {
            put(dest + "/EMPTY", "keep");
            injected = true;
        }
    });
    EXPECT_THROW(restore.restore({saved.archivePath, dest}, race, cancel), Error);
    EXPECT_TRUE(injected);
    EXPECT_EQ(get(dest + "/EMPTY"), "keep");
    EXPECT_EQ(fs.enumerate(dest).size(), 1u);
    fs.remove(dest + "/EMPTY");
    restore.restore({saved.archivePath, dest}, progress, cancel);
    EXPECT_TRUE(fs.enumerate(dest + "/empty").empty());
    EXPECT_THROW(restore.restore({saved.archivePath, dest}, progress, cancel), Error);
}

TEST_F(Operation, RejectEmptyMultipleAndLinkRoots) {
    auto writer = factory.createWriter(fs.createWrite(root + "/empty"));
    EXPECT_THROW(writer->finish(cancel), Error);
    writer = factory.createWriter(fs.createWrite(root + "/multiple"));
    ArchiveEntry e;
    e.type = EntryType::DIRECTORY;
    e.path = "a";
    writer->writeEntry(e, nullptr, cancel);
    e.path = "b";
    EXPECT_THROW(writer->writeEntry(e, nullptr, cancel), Error);
    writer = factory.createWriter(fs.createWrite(root + "/link"));
    e.type = EntryType::SYMLINK;
    e.linkTarget = "a";
    e.dataLen = 1;
    EXPECT_THROW(writer->writeEntry(e, nullptr, cancel), Error);
}

TEST_F(Operation, PlanDependencies) {
    RestorePlanner planner(fs.absolutePath(root));
    ArchiveEntry dir, a, b;
    dir.type = EntryType::DIRECTORY;
    dir.path = "d";
    EXPECT_THROW(planner.buildPlan({}), Error);
    a.path = "d/a";
    b.path = "d/b";
    b.type = EntryType::HARDLINK;
    b.linkTarget = "d/a";
    EXPECT_EQ(planner.buildPlan({dir, a, b}).links.size(), 1u);
    EXPECT_THROW(planner.buildPlan({dir, b}), Error);
    a.type = EntryType::DIRECTORY;
    EXPECT_THROW(planner.buildPlan({dir, a, b}), Error);
    a.type = b.type = EntryType::SYMLINK;
    a.linkTarget = "b";
    b.linkTarget = "a";
    EXPECT_THROW(planner.buildPlan({dir, a, b}), Error);
    EXPECT_THROW(planner.buildPlan({dir, a}), Error);
    a.linkTarget = "../outside";
    EXPECT_EQ(planner.buildPlan({dir, a, b}).links.size(), 2u);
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
    EXPECT_EQ(result.directories, 2u);
    dest += "/src";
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
    std::string stage;
    ProgressReporter stop([&](Phase phase, auto done, auto, auto) {
        if (phase == Phase::RESTORE && done == 6 && !busy) {
            stage = dest + "/" + fs.enumerate(dest).at(0);
            busy = fs.openRead(stage + "/src/a");
            cancel.request();
        }
    });
    try {
        service.restore({archive, dest}, stop, cancel);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::CANCELLED);
    }
    ASSERT_EQ(service.rollbackReport().size(), 3u);
    EXPECT_EQ(fs.absolutePath(service.rollbackReport()[0].path), fs.absolutePath(stage + "/src/a"));
    EXPECT_FALSE(service.rollbackReport()[0].reason.empty());
    EXPECT_FALSE(fs.exists(stage + "/src/b"));
    busy.reset();
    fs.remove(stage + "/src/a");
    fs.remove(stage + "/src");
    fs.remove(stage);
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
    std::string stage;
    ProgressReporter replace([&](Phase phase, auto done, auto, auto) {
        if (phase == Phase::RESTORE && done == 6 && !cancel.isCancelled()) {
            stage = dest + "/" + fs.enumerate(dest).at(0);
            std::filesystem::rename(std::filesystem::u8path(stage + "/src/a"),
                                    std::filesystem::u8path(root + "/moved"));
            put(stage + "/src/a", "external");
            cancel.request();
        }
    });
    RestoreService service(factory);
    EXPECT_THROW(service.restore({archive, dest}, replace, cancel), Error);
    EXPECT_EQ(get(stage + "/src/a"), "external");
    EXPECT_FALSE(fs.exists(stage + "/src/b"));
    EXPECT_EQ(service.rollbackReport().size(), 3u);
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
    EXPECT_EQ(get(dest + "/src/a"), "abc");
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
    auto info = fs.fileInfo(dest + "/src/alias");
    EXPECT_TRUE(info.junction);
    EXPECT_EQ(info.linkTarget, fs.absolutePath(root + "/outside"));
    fs.remove(dest + "/src/alias");
    fs.remove(dest + "/src");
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
    dest += "/src";
    EXPECT_EQ(fs.fileInfo(dest + "/a").id, fs.fileInfo(dest + "/b").id);
    EXPECT_EQ(fs.fileInfo(dest + "/c").linkTarget, "a");
    put(dest + "/a", "updated");
    EXPECT_EQ(get(dest + "/b"), "updated");
    EXPECT_EQ(get(dest + "/c"), "updated");
    EXPECT_EQ(get(src + "/a"), "original");
}

TEST_F(Operation, FilterAndRelativeExternalLinkUseOriginalTree) {
    auto source = root + "/folder", dest = root + "/out";
    fs.createDirectory(source);
    fs.createDirectory(source + "/sub");
    put(source + "/sub/payload", "abc");
    put(source + "/ignored", "skip");
    ASSERT_TRUE(CreateSymbolicLinkW(std::filesystem::u8path(source + "/link").c_str(),
                                   L"..\\peer", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
    BackupOptions options{source, root + "/archive"};
    options.filter.paths = {"sub/payload", "link"};
    auto saved = BackupService(tasks, factory).backup(options, progress, cancel);
    EXPECT_EQ(saved.entryCount, 4u);
    fs.createDirectory(dest);
    put(dest + "/peer", "existing");
    auto result = RestoreService(factory).restore({saved.archivePath, dest}, progress, cancel);
    EXPECT_EQ(get(result.actualPath + "/sub/payload"), "abc");
    EXPECT_FALSE(fs.exists(result.actualPath + "/ignored"));
    EXPECT_EQ(fs.fileInfo(result.actualPath + "/link").linkTarget, "..\\peer");
    EXPECT_EQ(get(result.actualPath + "/link"), "existing");
}

TEST_F(Operation, UnsupportedTypeRejectedBeforeRestore) {
    auto path = root + "/unsupported.bkm";
    auto writer = factory.createWriter(fs.createWrite(path));
    ArchiveEntry e;
    e.path = "d";
    e.type = EntryType::DIRECTORY;
    writer->writeEntry(e, nullptr, cancel);
    e.path = "d/pipe";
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
