#include "file_fixture.h"
#include "core/operations/restore/restore_service.h"
#include "core/operations/backup/backup_service.h"

namespace bm::test {

TEST_F(FileFixture, MetadataRoundTrip) {
    ArchiveFactory factory;
    TaskCoordinator tasks;
    ProgressReporter progress;
    CancelToken cancel;
    std::string src = root + "/src", dest = root + "/out", file = root + "/a.bkm";
    fs.createDirectory(src);
    fs.createDirectory(src + "/sub");
    put(src + "/sub/data", "abc");
    MetadataService metadata(fs);
    auto original = metadata.readMetadata(src + "/sub/data");
    ASSERT_FALSE(original.ownerSid.empty());
    ASSERT_FALSE(original.dacl.empty());
    auto directory = metadata.readMetadata(src + "/sub");
    directory.lastWriteTime -= 100000000;
    metadata.restoreMetadata(src + "/sub", directory, MetadataMode::REQUIRE_ALL);
    BackupService(tasks, factory).backup({src, file}, progress, cancel);
    auto result = RestoreService(factory).restore({file, dest, MetadataMode::REQUIRE_ALL}, progress, cancel);
    EXPECT_TRUE(result.warnings.empty());
    dest += "/src";
    EXPECT_EQ(metadata.readMetadata(dest).lastWriteTime, metadata.readMetadata(src).lastWriteTime);
    auto restored = metadata.readMetadata(dest + "/sub/data");
    EXPECT_EQ(restored.creationTime, original.creationTime);
    EXPECT_EQ(restored.lastWriteTime, original.lastWriteTime);
    EXPECT_EQ(restored.ownerSid, original.ownerSid);
    EXPECT_EQ(restored.groupSid, original.groupSid);
    EXPECT_EQ(metadata.readMetadata(dest + "/sub").lastWriteTime, directory.lastWriteTime);
}

TEST_F(FileFixture, MetadataModesAndRollback) {
    ArchiveFactory factory;
    ProgressReporter progress;
    CancelToken cancel;
    auto file = root + "/a.bkm";
    auto writer = factory.createWriter(fs.createWrite(file));
    ArchiveEntry e;
    e.path = "sub";
    e.type = EntryType::DIRECTORY;
    e.metadata.emplace();
    e.metadata->dacl = {1, 2, 3};
    e.metadata->attributes = FILE_ATTRIBUTE_READONLY;
    writer->writeEntry(e, nullptr, cancel);
    writer->finish(cancel);
    RestoreService service(factory);
    auto best = service.restore({file, root + "/best"}, progress, cancel);
    ASSERT_EQ(best.warnings.size(), 1u);
    EXPECT_EQ(best.warnings[0].path, "sub");
    ASSERT_TRUE(SetFileAttributesW(std::filesystem::u8path(root + "/best/sub").c_str(), FILE_ATTRIBUTE_NORMAL));
    EXPECT_THROW(service.restore({file, root + "/strict", MetadataMode::REQUIRE_ALL}, progress, cancel), Error);
    EXPECT_FALSE(fs.exists(root + "/strict"));
    auto none = service.restore({file, root + "/none", MetadataMode::NONE}, progress, cancel);
    EXPECT_TRUE(none.warnings.empty());
    EXPECT_FALSE(MetadataService(fs).readMetadata(root + "/none/sub").attributes & FILE_ATTRIBUTE_READONLY);
}

} // namespace bm::test
