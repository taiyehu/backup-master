#include "file_fixture.h"
#include "core/operations/verify/verify_service.h"
#include "core/operations/backup/backup_service.h"

namespace bm::test {

TEST_F(FileFixture, VerifyReadOnlyAndDamage) {
    ArchiveFactory factory;
    TaskCoordinator tasks;
    ProgressReporter progress;
    CancelToken cancel;
    auto src = root + "/src", file = root + "/archive";
    fs.createDirectory(src);
    put(src + "/data", std::string(8192, 'x'));
    BackupOptions options{src, file};
    options.archive = {CompressionAlgo::HUFFMAN, CipherAlgo::AES_256_CBC, "secret"};
    BackupService(tasks, factory).backup(options, progress, cancel);
    auto original = get(file);
    VerifyService service(factory);
    auto result = service.verify({file, "secret"}, progress, cancel);
    EXPECT_EQ(result.info.version, 2);
    EXPECT_EQ(result.info.compression, CompressionAlgo::HUFFMAN);
    EXPECT_EQ(result.info.cipher, CipherAlgo::AES_256_CBC);
    EXPECT_EQ(result.scanned.entryCount, 1u);
    EXPECT_GT(result.scanned.plaintextSize, 8192u);
    EXPECT_THROW(service.verify({file, "wrong"}, progress, cancel), Error);
    EXPECT_EQ(get(file), original);
    put(file, original + "tail");
    EXPECT_THROW(service.verify({file, "secret"}, progress, cancel), Error);
    EXPECT_EQ(get(file), original + "tail");
    EXPECT_EQ(fs.enumerate(root).size(), 2u);
}

} // namespace bm::test
