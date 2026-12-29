#include "core/task/progress.h"
#include <gtest/gtest.h>
#include <thread>
#include <vector>

using namespace bm;
using namespace std::chrono_literals;

TEST(Progress, PhaseThrottleAndCompletion) {
    ProgressReporter::Clock::time_point now{};
    std::vector<uint64_t> seen;
    ProgressReporter reporter([&](Phase phase, uint64_t current, uint64_t total, auto path) {
        EXPECT_EQ(total, phase == Phase::SCAN ? 0u : 10u);
        if (current) {
            EXPECT_EQ(path, "文件");
        }
        seen.push_back(current);
    }, [&] { return now; });
    reporter.reportPhase(Phase::SCAN);
    reporter.report(Phase::SCAN, 0, 0, "");
    reporter.report(Phase::SCAN, 0, 0, "", true);
    reporter.setTotal(10);
    reporter.reportPhase(Phase::WRITE);
    now += 99ms;
    reporter.report(Phase::WRITE, 1, 10, "文件");
    now += 1ms;
    reporter.report(Phase::WRITE, 2, 10, "文件");
    reporter.report(Phase::WRITE, 10, 10, "文件");
    EXPECT_EQ(seen, (std::vector<uint64_t>{0, 0, 0, 2, 10}));
}

TEST(Cancel, ConcurrentRequestsAreIsolated) {
    CancelToken token, other;
    std::thread worker([&] { token.request(); });
    std::thread second([&] { token.request(); });
    worker.join();
    second.join();
    EXPECT_TRUE(token.isCancelled());
    EXPECT_FALSE(other.isCancelled());
    EXPECT_THROW(token.check(), Error);
    EXPECT_NO_THROW(other.check());
}
