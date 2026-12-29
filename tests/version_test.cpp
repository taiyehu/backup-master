#include <backup/core.h>
#include <gtest/gtest.h>

TEST(CoreApi, Version) {
    ASSERT_NE(bm_version(), nullptr);
    EXPECT_STREQ(bm_version(), "1.0.0");
    EXPECT_EQ(bm_version(), bm_version());
}
