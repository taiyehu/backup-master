#include "file_fixture.h"
#include <backup/core.h>
#include "core/codec/crypto/checksum.h"
#include <cstring>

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
        bm_free(saved.warnings);
        bm_free(restored.actual_path);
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
    EXPECT_EQ(saved.entry_count, 4u);
    EXPECT_EQ(saved.data_bytes, 140003u);
    ASSERT_STREQ(saved.archive_path, fs.absolutePath(archive).c_str());
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(restored.file_count, 2u);
    ASSERT_STREQ(restored.actual_path, fs.absolutePath(dest + "/源").c_str());
    EXPECT_EQ(restored.directory_count, 2u);
    EXPECT_EQ(fs.enumerate(dest + "/源"), fs.enumerate(src));
    for (auto file : {"/a", "/b"}) EXPECT_EQ(get(src + file), get(dest + "/源" + file));
    EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_ERR_CONFLICT);
}

TEST_F(Workflow, EmptyFileAndOldRestoreResult) {
    auto input = src + "/empty";
    put(input, "");
    backup.source_root = input.c_str();
    bm_filter filter{"name", "*"};
    backup.filters = &filter;
    backup.filter_count = 1;
    EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_INVALID_ARG);
    EXPECT_FALSE(fs.exists(archive));
    backup.filter_count = 0;
    backup.filters = nullptr;
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK);
    EXPECT_EQ(saved.entry_count, 1u);
    EXPECT_EQ(saved.data_bytes, 0u);
    restored.struct_size = offsetof(bm_restore_result, actual_path);
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK);
    EXPECT_EQ(restored.actual_path, nullptr);
    EXPECT_EQ(restored.directory_count, 0u);
    EXPECT_EQ(restored.file_count, 1u);
    EXPECT_EQ(fs.fileInfo(dest + "/empty").size, 0u);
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
            s.busy = s.self->fs.openRead(s.self->dest + "/" + s.self->fs.enumerate(s.self->dest).at(0) + "/源/a");
            bm_cancel_request(s.self->token);
        }
    };
    ASSERT_EQ(bm_restore_execute(&restore, &restored, callback, &state, token, &error), BM_ERR_CANCELLED);
    ASSERT_NE(restored.rollback, nullptr);
    ASSERT_EQ(restored.rollback->count, 3u);
    auto staged = dest + "/" + fs.enumerate(dest).at(0) + "/源";
    EXPECT_EQ(fs.absolutePath(restored.rollback->items[0].path), fs.absolutePath(staged + "/a"));
    EXPECT_NE(*restored.rollback->items[0].reason, 0);
    EXPECT_EQ(fs.enumerate(staged), std::vector<std::string>{"a"});
}

TEST_F(Workflow, EncryptedDiagnosticsBeforeRestore) {
    backup.password = "特别!口令#42";
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK);
    auto bytes = get(archive);
    ASSERT_GT(bytes.size(), 212u);
    auto check = [&](const char* password, int expected, const char* message) {
        restore.password = password;
        EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), expected);
        EXPECT_NE(std::strstr(error.message, message), nullptr) << error.message;
        EXPECT_EQ(std::strstr(error.message, backup.password), nullptr);
        EXPECT_EQ(std::strstr(error.message, "wrong-secret"), nullptr);
        EXPECT_FALSE(fs.exists(dest));
#ifndef BM_DISABLE_VERIFY
        bm_verify_options request{sizeof(request), archive.c_str(), password};
        bm_verify_result report{sizeof(report)};
        EXPECT_EQ(bm_verify_execute(&request, &report, nullptr, nullptr, token, &error), expected);
        EXPECT_NE(std::strstr(report.reason, message), nullptr);
        EXPECT_EQ(report.valid, 0);
#endif
    };
    check(nullptr, BM_ERR_PASSWORD_REQUIRED, "请输入密码");
    check("wrong-secret", BM_ERR_PASSWORD, "密码错误");
    put(archive, bytes.substr(0, bytes.size() - 1));
    check(backup.password, BM_ERR_FORMAT, "不完整");
    put(archive, bytes + "!");
    check(backup.password, BM_ERR_FORMAT, "尾随");
    auto damaged = bytes;
    damaged[212] ^= 1;
    put(archive, damaged);
    check(backup.password, BM_ERR_INTEGRITY, "密文校验失败");
    check("wrong-secret", BM_ERR_INTEGRITY, "密文校验失败");
    damaged = bytes;
    damaged[176] ^= 1;
    put(archive, damaged);
    check(backup.password, BM_ERR_FORMAT, "归档头已损坏");
    auto crc = Crc32::compute(damaged.data(), 208);
    std::memcpy(damaged.data() + 208, &crc, 4);
    put(archive, damaged);
    check(backup.password, BM_ERR_INTEGRITY, "认证失败");
    put(archive, bytes);
    restore.password = backup.password;
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK);
    EXPECT_EQ(get(dest + "/源/b"), get(src + "/b"));
}

TEST_F(Workflow, UnsupportedArchiveVersions) {
    for (int version : {1, 2, 99}) {
        std::string bytes(128, 0);
        bytes.replace(0, 4, "BKMA");
        bytes[4] = char(version);
        put(archive, bytes);
        EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_ERR_UNSUPPORTED);
        EXPECT_NE(std::strstr(error.message, "仅支持 BKM v3"), nullptr);
        EXPECT_FALSE(fs.exists(dest));
    }
}

TEST_F(Workflow, CombinedRulesPruneBeforeOpening) {
    fs.createDirectory(src + "/docs");
    fs.createDirectory(src + "/docs/Cache");
    auto locked = fs.createWrite(src + "/docs/Cache/locked.pdf");
    put(src + "/docs/keep.pdf", "keep");
    put(src + "/docs/draft1.PDF", "draft");
    put(src + "/docs/other.txt", "other");
    put(src + "/outside.pdf", "outside");
    put(src + "/docs/internal.pdf", "private");
    bm_filter rules[]{{"exclude-name","DRAFT?.pdf"}, {"include-path","docs"}, {"exclude-name","cache"},
                      {"exclude-path","docs/internal.pdf"}, {"name","*.pdf"}, {"name","*.md"}};
    backup.filters = rules;
    backup.filter_count = uint32_t(std::size(rules));
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(fs.enumerate(dest + "/源"), (std::vector<std::string>{"docs"}));
    EXPECT_EQ(fs.enumerate(dest + "/源/docs"), (std::vector<std::string>{"keep.pdf"}));
    EXPECT_EQ(get(dest + "/源/docs/keep.pdf"), "keep");
}

TEST_F(Workflow, NameExclusionRejectsConflictsAndEmptyResults) {
    bm_filter rule{"exclude-name", "*"};
    backup.filters = &rule;
    backup.filter_count = 1;
    EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_FILTER_EMPTY);
    auto single = src + "/a";
    backup.source_root = single.c_str();
    EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_INVALID_ARG);
    backup.source_root = src.c_str();
    rule.value = "a";
    ASSERT_TRUE(CreateSymbolicLinkW(std::filesystem::u8path(src + "/alias").c_str(), L"a",
                                  SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
    EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_CONFLICT);
    EXPECT_FALSE(fs.exists(archive));
    fs.remove(src + "/alias");
    std::filesystem::create_hard_link(std::filesystem::u8path(single), std::filesystem::u8path(src + "/alias"));
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK);
    EXPECT_FALSE(fs.exists(dest + "/源/a"));
    EXPECT_EQ(get(dest + "/源/alias"), get(single));
}

TEST_F(Workflow, WindowsFiltersAndEarlyExclusion) {
    ASSERT_STREQ(bm_supported_file_types(), "file|dir|symlink|hardlink|junction");
    bm_filter filter{"type", nullptr};
    backup.filters = &filter;
    backup.filter_count = 1;
    for (auto value : {"pipe", "socket", "device"}) {
        filter.value = value;
        EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_UNSUPPORTED);
    }
    for (auto value : {"S-not-a-sid", "BM_Invalid_Account_32077"}) {
        filter = {"owner", value};
        EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_INVALID_ARG);
    }
    filter = {"exclude-path", "..\\bad"};
    EXPECT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_ERR_INVALID_ARG);
    auto lock = fs.createWrite(src + "/空/locked");
    std::filesystem::create_hard_link(std::filesystem::u8path(src + "/a"), std::filesystem::u8path(src + "/空/z"));
    bm_filter filters[]{{"exclude-path","空\\locked"},{"exclude-path","a"},{"type","hardlink"},
                        {"include-path","空\\z"},{"min-size","3"},{"max-size","3"}};
    backup.filters = filters;
    backup.filter_count = uint32_t(std::size(filters));
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(saved.entry_count, 3u);
    EXPECT_EQ(saved.data_bytes, 3u);
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(get(dest + "/源/空/z"), get(src + "/a"));
    EXPECT_FALSE(fs.exists(dest + "/源/a"));
}

TEST_F(Workflow, JunctionFilterDoesNotTraverse) {
    auto external = root + "\\outside";
    fs.createDirectory(external);
    put(external + "/hidden", "external");
    junction(src + "/join", external);
    auto link = std::filesystem::u8path(src + "/link");
    ASSERT_TRUE(CreateSymbolicLinkW(link.c_str(), std::filesystem::u8path(external).c_str(),
                SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
    bm_filter filter{"type","junction"};
    backup.filters = &filter;
    backup.filter_count = 1;
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(saved.entry_count, 2u);
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(fs.enumerate(dest + "/源"), (std::vector<std::string>{"join"}));
    EXPECT_TRUE(fs.fileInfo(dest + "/源/join").junction);
    EXPECT_EQ(fs.fileInfo(dest + "/源/join").linkTarget, external);
    fs.remove(dest + "/源/join");
    fs.remove(src + "/join");
    fs.remove(src + "/link");
    EXPECT_EQ(get(external + "/hidden"), "external");
}

TEST_F(Workflow, SparseFilePreservesLogicalBytes) {
    auto path = src + "/a";
    {
        auto handle = fs.openAttributes(path, GENERIC_WRITE);
        DWORD returned{};
        ASSERT_TRUE(DeviceIoControl(handle.get(), FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr));
    }
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    ASSERT_NE(saved.warnings, nullptr);
    EXPECT_NE(std::strstr(saved.warnings, "稀疏"), nullptr);
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK);
    EXPECT_EQ(get(dest + "/源/a"), get(path));
}

TEST_F(Workflow, SelectedAliasesShareContent) {
    std::filesystem::create_hard_link(std::filesystem::u8path(src + "/a"), std::filesystem::u8path(src + "/z"));
    bm_filter filter{"type","hardlink"};
    backup.filters = &filter;
    backup.filter_count = 1;
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(saved.entry_count, 3u);
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(fs.fileInfo(dest + "/源/a").id, fs.fileInfo(dest + "/源/z").id);
}

TEST_F(Workflow, NamedStreamWarningAndShortResult) {
    put(src + "/a:Zone.Identifier", "[ZoneTransfer]\r\nZoneId=3");
    auto shortResult = saved;
    shortResult.struct_size = offsetof(bm_backup_result, warnings);
    char marker{};
    shortResult.warnings = &marker;
    ASSERT_EQ(bm_backup_execute(&backup, &shortResult, nullptr, nullptr, token, &error), BM_OK) << error.message;
    bm_free(shortResult.archive_path);
    EXPECT_EQ(shortResult.warnings, &marker);
    backup.overwrite = BM_OVERWRITE_REPLACE;
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    ASSERT_NE(saved.warnings, nullptr);
    EXPECT_NE(std::strstr(saved.warnings, "源/a"), nullptr);
    EXPECT_NE(std::strstr(saved.warnings, "ADS"), nullptr);
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK);
    EXPECT_EQ(get(dest + "/源/a"), get(src + "/a"));
    EXPECT_FALSE(std::filesystem::exists(std::filesystem::u8path(dest + "/源/a:Zone.Identifier")));
}

TEST_F(Workflow, ExtendedOptionsAndPassword) {
    bm_filter filters[]{{"name", "b"}, {"type", "file"}, {"after", "2000-01-01"}, {"min-size", "140000"}};
    backup.filters = filters;
    backup.filter_count = 4;
    backup.compression = BM_HUFFMAN;
    backup.password = "一次性测试";
    ASSERT_EQ(bm_backup_execute(&backup, &saved, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(saved.entry_count, 2u);
    EXPECT_LT(fs.fileInfo(archive).size, 140000u);
    restore.password = "错误";
    EXPECT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_ERR_PASSWORD);
    EXPECT_FALSE(fs.exists(dest));
    restore.metadata_mode = BM_METADATA_NONE;
    restore.password = backup.password;
    ASSERT_EQ(bm_restore_execute(&restore, &restored, nullptr, nullptr, token, &error), BM_OK) << error.message;
    EXPECT_EQ(get(src + "/b"), get(dest + "/源/b"));
    EXPECT_FALSE(fs.exists(dest + "/源/a"));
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
    EXPECT_EQ(fs.enumerate(src), fs.enumerate(dest + "/源"));
    for (auto file : {"/a", "/b"}) EXPECT_EQ(get(src + file), get(dest + "/源" + file));
}

} // namespace bm::test
