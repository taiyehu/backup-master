#include "api/adapter.h"
#include <gtest/gtest.h>
#include <thread>

extern "C" int exercise_c_api(void);

namespace bm::api {

TEST(CoreApi, CClientAndCancellationLifecycle) {
    EXPECT_EQ(exercise_c_api(), BM_OK);
    bm_cancel_request(nullptr);
    bm_cancel_destroy(nullptr);
    auto destroy = &bm_cancel_destroy;
    std::unique_ptr<bm_cancel, decltype(destroy)> one(bm_cancel_create(), destroy);
    std::unique_ptr<bm_cancel, decltype(destroy)> two(bm_cancel_create(), destroy);
    ASSERT_TRUE(one);
    ASSERT_TRUE(two);
    EXPECT_FALSE(one->token.isCancelled());
    std::thread requester([&] { bm_cancel_request(one.get()); });
    requester.join();
    EXPECT_TRUE(one->token.isCancelled());
    bm_cancel_request(one.get());
    EXPECT_FALSE(two->token.isCancelled());
}

TEST(CoreApi, StructureBoundaries) {
    struct Options {
        uint32_t struct_size;
        uint32_t required;
        uint64_t extension;
    };
    constexpr size_t offset = offsetof(Options, extension);
    Options options{sizeof(Options) - 1, 5, 6};
    EXPECT_EQ(readField(&options, offsetof(Options, required), 0u), 5u);
    EXPECT_EQ(readField(&options, offset, uint64_t{7}), 7u);
    EXPECT_FALSE(writeField(&options, offset, uint64_t{8}));
    EXPECT_EQ(options.extension, 6u);
    options.struct_size = sizeof(options);
    EXPECT_TRUE(writeField(&options, offset, uint64_t{8}));
    EXPECT_EQ(options.extension, 8u);
    options.struct_size += 8;
    EXPECT_EQ(readField(&options, offset, uint64_t{}), 8u);
    EXPECT_FALSE(writeField(&options, sizeof(Options), 1u));
    EXPECT_FALSE(writeField(&options, SIZE_MAX, 1u));
    EXPECT_FALSE(writeField(&options, 0, 0u));
    options.struct_size = 0;
    EXPECT_FALSE(hasField(&options, 0, 4));
    EXPECT_FALSE(hasField<Options>(nullptr, 0, 4));
}

TEST(CoreApi, MapsErrorsWithoutLeakingDetails) {
    bm_error error{};
    const int codes[] = {BM_OK, BM_ERR_INVALID_ARG, BM_ERR_NOT_FOUND, BM_ERR_IO,
                         BM_ERR_FORMAT, BM_ERR_PASSWORD, BM_ERR_INTEGRITY, BM_ERR_CONFLICT,
                         BM_ERR_UNSUPPORTED, BM_ERR_CANCELLED, BM_ERR_BUSY,
                         BM_ERR_FILTER_EMPTY, BM_ERR_INTERNAL};
    for (int i = 1; i <= 12; ++i) {
        EXPECT_EQ(codes[i], i);
        auto rc = invoke(&error, [&] { throw Error(static_cast<ErrorCode>(i), "失败", "文件"); });
        EXPECT_EQ(rc, codes[i]);
        EXPECT_EQ(error.code, rc);
        EXPECT_STREQ(error.message, i == BM_ERR_PASSWORD ? "密码错误或归档已损坏" : "失败：文件");
    }
    EXPECT_EQ(invoke(&error, [] { throw std::bad_alloc{}; }), BM_ERR_INTERNAL);
    EXPECT_STREQ(error.message, "内存分配失败");
    EXPECT_EQ(invoke(&error, [] { throw std::runtime_error("secret"); }), BM_ERR_INTERNAL);
    EXPECT_STREQ(error.message, "内部错误");
    EXPECT_EQ(invoke(nullptr, [] { throw 1; }), BM_ERR_INTERNAL);
    EXPECT_EQ(invoke(&error, [] {}), BM_OK);
    EXPECT_STREQ(error.message, "");
}

TEST(CoreApi, TruncatesOnUtf8BoundariesAndForwardsProgress) {
    bm_error error{};
    auto path = std::string(501, 'x') + "中文";
    EXPECT_EQ(invoke(&error, [&] { throw Error(ErrorCode::IO, "失败", path); }), BM_ERR_IO);
    EXPECT_EQ(std::string(error.message), "失败：" + std::string(501, 'x'));
    bm_progress observed{};
    auto reporter = makeProgress([](const bm_progress* info, void* context) {
        *static_cast<bm_progress*>(context) = *info;
    }, &observed);
    reporter.report(Phase::WRITE, 12, 15, std::string(257, 'a') + "中文");
    EXPECT_EQ(observed.phase, 2);
    EXPECT_EQ(observed.processed_bytes, 12u);
    EXPECT_EQ(observed.total_bytes, 15u);
    EXPECT_EQ(std::string(observed.current_path), std::string(257, 'a'));
}

TEST(CoreApi, ReleasesWholeDynamicResult) {
    struct Result { char* path; };
    auto block = allocateResult(sizeof(Result) + 4);
    auto result = new (block.get()) Result{};
    result->path = reinterpret_cast<char*>(result + 1);
    std::memcpy(result->path, "abc", 4);
    EXPECT_STREQ(result->path, "abc");
    bm_free(block.release());
    bm_free(nullptr);
}

} // namespace bm::api
