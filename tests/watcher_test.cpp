#include "file_fixture.h"
#include "core/filesystem/windows_directory_watcher.h"
#include <condition_variable>
#include <mutex>

namespace bm::test {
TEST_F(FileFixture, WatcherSurvivesStartupThread) {
    std::atomic<unsigned> calls{};
    WindowsDirectoryWatcher watcher;
    std::thread starter([&] {
        watcher.start(root, [&](DWORD error) {
            EXPECT_EQ(error, 0u);
            ++calls;
        });
    });
    starter.join();
    Sleep(650);
    EXPECT_EQ(calls.load(), 0u);
    put(root + "/change", "x");
    for (int i = 0; !calls && i < 100; ++i) Sleep(20);
    watcher.stop();
    EXPECT_GT(calls.load(), 0u);
}

TEST_F(FileFixture, WatcherChangeAndStop) {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned calls = 0;
    fs.createDirectory(root + "/sub");
    WindowsDirectoryWatcher watcher;
    watcher.start(root, [&](DWORD error) {
        std::lock_guard<std::mutex> lock(mutex);
        EXPECT_EQ(error, 0u);
        ++calls;
        changed.notify_all();
    });
    auto action = [&](auto change) {
        std::unique_lock<std::mutex> lock(mutex);
        auto before = calls;
        change();
        EXPECT_TRUE(changed.wait_for(lock, std::chrono::seconds(3), [&] { return calls > before; }));
    };
    auto a = root + "/sub/a", b = root + "/sub/b";
    action([&] { put(a, "a"); });
    action([&] { put(a, "changed"); });
    action([&] { std::filesystem::rename(std::filesystem::u8path(a), std::filesystem::u8path(b)); });
    action([&] { fs.remove(b); });
    watcher.stop();
    watcher.stop();
    auto stopped = calls;
    put(a, "again");
    EXPECT_EQ(stopped, calls);
}
} // namespace bm::test
