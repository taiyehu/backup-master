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
    auto path = std::filesystem::u8path(src + "/sub/data");
    ASSERT_TRUE(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM));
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
    EXPECT_EQ(restored.attributes, original.attributes);
    auto protection = [](Metadata& record) {
        SECURITY_DESCRIPTOR_CONTROL control{};
        DWORD revision{};
        EXPECT_TRUE(GetSecurityDescriptorControl(record.dacl.data(), &control, &revision));
        return control & (SE_DACL_PROTECTED | SE_DACL_AUTO_INHERITED);
    };
    EXPECT_EQ(protection(original), protection(restored));
    EXPECT_EQ(restored.creationTime, original.creationTime);
    EXPECT_EQ(restored.lastWriteTime, original.lastWriteTime);
    EXPECT_EQ(restored.ownerSid, original.ownerSid);
    EXPECT_EQ(restored.groupSid, original.groupSid);
    EXPECT_EQ(metadata.readMetadata(dest + "/sub").lastWriteTime, directory.lastWriteTime);
}

TEST_F(FileFixture, ProtectedAclAndSpecialAttributes) {
    MetadataService metadata(fs);
    auto path = root + "/file";
    put(path, "payload");
    auto m = metadata.readMetadata(path);
    ASSERT_TRUE(SetSecurityDescriptorControl(m.dacl.data(), SE_DACL_PROTECTED, SE_DACL_PROTECTED));
    EXPECT_TRUE(metadata.restoreMetadata(path, m, MetadataMode::REQUIRE_ALL).empty());
    auto actual = metadata.readMetadata(path);
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision{};
    ASSERT_TRUE(GetSecurityDescriptorControl(actual.dacl.data(), &control, &revision));
    EXPECT_TRUE(control & SE_DACL_PROTECTED);
    EXPECT_THROW(metadata.backupWarning(path, FILE_ATTRIBUTE_ENCRYPTED), Error);
    EXPECT_FALSE(metadata.backupWarning(path, FILE_ATTRIBUTE_COMPRESSED).empty());
    EXPECT_FALSE(metadata.backupWarning(path, FILE_ATTRIBUTE_SPARSE_FILE).empty());
    EXPECT_THROW(metadata.readMetadata(root + "/missing"), Error);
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
