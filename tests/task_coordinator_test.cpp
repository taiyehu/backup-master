#include "core/task/task_coordinator.h"
#include <gtest/gtest.h>
#include <future>
#include <vector>

using namespace std::chrono_literals;

TEST(TaskCoordinator, SingleWinnerAndRetryAfterRelease) {
    bm::TaskCoordinator tasks;
    std::promise<void> start;
    auto gate = start.get_future().share();
    std::vector<std::future<bool>> racers;
    for (int i = 0; i < 12; ++i) {
        racers.push_back(std::async(std::launch::async, [&, gate] {
            gate.wait();
            return tasks.tryStartBackup();
        }));
    }
    start.set_value();
    int winners = 0;
    for (auto& racer : racers) {
        winners += racer.get();
    }
    ASSERT_EQ(winners, 1);
    EXPECT_FALSE(tasks.tryStartBackup());
    std::atomic<bool> stop{false};
    auto waiter = std::async(std::launch::async, [&] {
        tasks.waitUntilAvailable(stop);
        return tasks.tryStartBackup();
    });
    EXPECT_EQ(waiter.wait_for(30ms), std::future_status::timeout);
    tasks.finishBackup();
    EXPECT_TRUE(waiter.get());
    tasks.finishBackup();
}

TEST(TaskCoordinator, StopWakesWithoutReleasingSlot) {
    bm::TaskCoordinator tasks;
    ASSERT_TRUE(tasks.tryStartBackup());
    std::atomic<bool> stop{false};
    auto waiter = std::async(std::launch::async, [&] { tasks.waitUntilAvailable(stop); });
    EXPECT_EQ(waiter.wait_for(30ms), std::future_status::timeout);
    stop = true;
    tasks.notifyStop();
    EXPECT_EQ(waiter.wait_for(2s), std::future_status::ready);
    EXPECT_FALSE(tasks.tryStartBackup());
    tasks.finishBackup();
    waiter.get();
}
