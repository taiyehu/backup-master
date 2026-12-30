#include "file_fixture.h"
#include <backup/core.h>

namespace bm::test {

TEST_F(FileFixture, VerifyApiReportBoundsAndCancellation) {
    auto source = root + "/src", path = root + "/test.bkm";
    fs.createDirectory(source);
    put(source + "/内容", "unique-content-for-crc");
    bm_backup_options input{sizeof(input), source.c_str(), path.c_str()};
    bm_backup_result saved{sizeof(saved)};
    ASSERT_EQ(bm_backup_execute(&input, &saved, nullptr, nullptr, nullptr, nullptr), BM_OK);
    bm_free(saved.archive_path);
    bm_verify_options options{sizeof(options), path.c_str()};
    bm_verify_result result{sizeof(result)};
    auto run = [&](bm_cancel_t token = nullptr) {
        return bm_verify_execute(&options, &result, nullptr, nullptr, token, nullptr);
    };
    ASSERT_EQ(run(), BM_OK);
    EXPECT_EQ(result.valid, 1);
    EXPECT_EQ(result.entry_count, 2u);
    EXPECT_EQ(result.compression, BM_NONE);
    EXPECT_EQ(result.encrypted, 0);
    result.struct_size = offsetof(bm_verify_result, entry_count);
    result.entry_count = 123;
    auto token = bm_cancel_create();
    ASSERT_NE(token, nullptr);
    bm_cancel_request(token);
    EXPECT_EQ(run(token), BM_ERR_CANCELLED);
    bm_cancel_destroy(token);
    EXPECT_EQ(result.valid, 0);
    EXPECT_EQ(result.entry_count, 123u);
    result.struct_size = sizeof(result);
    auto data = get(path);
    auto pos = data.find("unique-content-for-crc");
    ASSERT_NE(pos, std::string::npos);
    data[pos] ^= 1;
    put(path, data);
    EXPECT_EQ(run(), BM_ERR_INTEGRITY);
    EXPECT_STREQ(result.failed_entry, "src/内容");
    EXPECT_NE(result.reason[0], 0);
    options.struct_size = sizeof(uint32_t);
    EXPECT_EQ(run(), BM_ERR_INVALID_ARG);
    EXPECT_EQ(result.failed_entry[0], 0);
}

} // namespace bm::test
