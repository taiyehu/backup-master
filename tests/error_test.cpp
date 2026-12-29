#include "core/common/error.h"
#include <gtest/gtest.h>

TEST(Error, CarriesCategoryReasonAndObject) {
    try {
        throw bm::Error(bm::ErrorCode::IO, "读取失败", "文档/a.txt");
    } catch (const bm::Error& error) {
        const std::exception& base = error;
        EXPECT_STREQ(base.what(), "读取失败");
        EXPECT_EQ(error.code(), bm::ErrorCode::IO);
        EXPECT_EQ(error.object(), "文档/a.txt");
    }
    EXPECT_TRUE(bm::Error(bm::ErrorCode::CANCELLED, "已取消").object().empty());
}
