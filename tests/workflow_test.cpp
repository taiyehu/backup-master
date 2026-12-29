#include "file_fixture.h"
#include <backup/core.h>

namespace bm::test {

class Workflow : public FileFixture {
protected:
    std::string src, archive, dest;
    bm_backup_options backup{};
    bm_restore_options restore{};
    bm_backup_result saved{};
    bm_restore_result restored{};
    bm_error error{};
    bm_cancel_t token{};

    void SetUp() override {
        FileFixture::SetUp();
        src = root + "/源";
        archive = root + "/包.bkm";
        dest = root + "/目标";
        fs.createDirectory(src);
        fs.createDirectory(src + "/空");
        put(src + "/a", std::string("a\0b", 3));
        put(src + "/b", std::string(140000, 'z'));
        backup = {sizeof(backup), src.c_str(), archive.c_str(), BM_OVERWRITE_FAIL};
        restore = {sizeof(restore), archive.c_str(), dest.c_str()};
        saved.struct_size = sizeof(saved);
        restored.struct_size = sizeof(restored);
        token = bm_cancel_create();
        ASSERT_NE(token, nullptr);
    }
    void TearDown() override {
        bm_cancel_destroy(token);
        bm_free(saved.archive_path);
        bm_free(restored.rollback);
        bm_free(restored.warnings);
        FileFixture::TearDown();
    }
};

TEST_F(Workflow, RoundTripAndBusy) {
    using Self = decltype(this);
    auto callback = [](const bm_progress* info, void* data) {
        auto self = static_cast<Self>(data);
        if (info->phase != 1) return;
        bm_backup_result other{};
        other.struct_size = sizeof(other);
        EXPECT_EQ(bm_backup_execute(&self->backup, &other, nullptr, nullptr, nullptr, nullptr), BM_ERR_BUSY);
    };
    ASSERT_EQ(bm_backup_execute(&backup, &saved, callback, this, token, &error), BM_OK) << error.message;
    EXPECT_EQ(saved.entry_count, 3u);
    EXPECT_EQ(saved.data_bytes, 140003u);
    ASSERT_STREQ(saved.archive_path, fs.absolutePath(archive).c_str());
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(restored.file_count, 2u);
    EXPECT_EQ(restored.directory_count, 1u);
    EXPECT_EQ(fs.enumerate(dest), fs.enumerate(src));
    for (auto file : {"/a", "/b"}) EXPECT_EQ(get(src + file), get(dest + file));
    EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_ERR_CONFLICT);
}

TEST_F(Workflow, StructSizesAndPreflight) {
    backup.struct_size = offsetof(bm_backup_options, archive_path);
    EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, nullptr, &error), BM_ERR_INVALID_ARG);
    backup.struct_size = offsetof(bm_backup_options, overwrite);
    saved.struct_size = offsetof(bm_backup_result, archive_path);
    saved.entry_count = 99;
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, nullptr, &error), BM_OK);
    EXPECT_EQ(saved.archive_path, nullptr);
    EXPECT_EQ(saved.entry_count, 99u);
    auto bytes = get(archive);
    // 元数据长度依文件系统而异，定位已知的文件负载，避免破坏条目头。
    auto payload = bytes.find(std::string(256, 'z'));
    ASSERT_NE(payload, bytes.npos);
    bytes[payload] ^= 1;
    put(archive, bytes);
    EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, nullptr, &error), BM_ERR_INTEGRITY);
    EXPECT_FALSE(fs.exists(dest));
}

TEST_F(Workflow, CancelAndResidualReport) {
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, nullptr, &error), BM_OK);
    fs.createDirectory(dest);
    using Self = decltype(this);
    struct State {
        Self self;
        FileHandle busy;
    } state{this, {}};
    auto callback = [](const bm_progress* info, void* data) {
        auto& s = *static_cast<State*>(data);
        if (info->phase == 3 && info->processed_bytes == 140003 && !s.busy) {
            s.busy = s.self->fs.openRead(s.self->dest + "/a");
            bm_cancel_request(s.self->token);
        }
    };
    ASSERT_EQ(bm_restore_execute(&restore, &restored, callback, &state, token, &error), BM_ERR_CANCELLED);
    ASSERT_NE(restored.rollback, nullptr);
    ASSERT_EQ(restored.rollback->count, 1u);
    EXPECT_EQ(fs.absolutePath(restored.rollback->items[0].path), fs.absolutePath(dest + "/a"));
    EXPECT_NE(*restored.rollback->items[0].reason, 0);
    EXPECT_EQ(fs.enumerate(dest), std::vector<std::string>{"a"});
}

TEST_F(Workflow, ExtendedOptionsAndPassword) {
    bm_filter filters[]{{"name", "b"}, {"type", "file"}, {"after", "2000-01-01"}, {"min-size", "140000"}};
    backup.filters = filters;
    backup.filter_count = 4;
    backup.compression = BM_HUFFMAN;
    backup.password = "一次性测试";
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(saved.entry_count, 1u);
    EXPECT_LT(fs.fileInfo(archive).size, 140000u);
    restore.password = "错误";
    EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_ERR_PASSWORD);
    EXPECT_FALSE(fs.exists(dest));
    restore.metadata_mode = BM_METADATA_NONE;
    restore.password = backup.password;
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(get(src + "/b"), get(dest + "/b"));
    EXPECT_FALSE(fs.exists(dest + "/a"));
}

TEST_F(Workflow, InterruptedReplacementAndRecovery) {
    put(archive, "prior archive");
    auto before = fs.enumerate(root);
    backup.overwrite = BM_OVERWRITE_REPLACE;
    backup.compression = BM_LZ77;
    backup.password = "临时密码";
    auto interrupt = [](const bm_progress* info, void* data) {
        if (info->phase == 2) bm_cancel_request(static_cast<bm_cancel_t>(data));
    };
    ASSERT_EQ(bm_backup_execute(&backup, &saved, interrupt, token, token, &error), BM_ERR_CANCELLED);
    EXPECT_EQ(get(archive), "prior archive");
    EXPECT_EQ(fs.enumerate(root), before);
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, nullptr, &error), BM_OK);
    auto bytes = get(archive);
    put(archive, bytes.substr(0, bytes.size() - 1));
    restore.password = backup.password;
    EXPECT_NE(bm_restore_execute(&restore, &restored, nullptr, nullptr, nullptr, &error), BM_OK);
    EXPECT_FALSE(fs.exists(dest));
    put(archive, bytes);
#ifndef BM_DISABLE_VERIFY
    bm_verify_options options{sizeof(options), archive.c_str(), "错误"};
    bm_verify_result report{sizeof(report)};
    EXPECT_EQ(bm_verify_execute(&options, &report, nullptr, nullptr, nullptr, &error), BM_ERR_PASSWORD);
    options.password = backup.password;
    ASSERT_EQ(bm_verify_execute(&options, &report, nullptr, nullptr, nullptr, &error), BM_OK);
    EXPECT_EQ(report.entry_count, saved.entry_count);
    EXPECT_EQ(report.compression, BM_LZ77);
    EXPECT_TRUE(report.encrypted);
    EXPECT_EQ(get(archive), bytes);
#endif
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, nullptr, &error), BM_OK);
    EXPECT_EQ(fs.enumerate(src), fs.enumerate(dest));
    for (auto file : {"/a", "/b"}) EXPECT_EQ(get(src + file), get(dest + file));
}

} // namespace bm::test
