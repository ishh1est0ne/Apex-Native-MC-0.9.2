#pragma once

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace mcl::core {

struct TaskSnapshot {
    bool busy = false;
    float progress = 0.0f;
    bool indeterminate = false;
    std::string title;
    std::string detail;
};

class TaskManager {
public:
    TaskManager() = default;
    ~TaskManager();

    TaskManager(const TaskManager&) = delete;
    TaskManager& operator=(const TaskManager&) = delete;

    bool IsBusy() const noexcept { return busy_.load(std::memory_order_acquire); }

    bool StartTask(const std::string& title,
                   std::function<void(TaskManager&, std::stop_token)> fn);

    void SetProgress(float value, const std::string& detail = {});
    void SetIndeterminate(bool indet, const std::string& detail = {});
    void Log(const std::string& line);
    void PostUiEvent(std::function<void()> cb);
    void DrainUiEvents();

    void Cancel();
    void WaitAndShutdown();

    TaskSnapshot Snapshot() const;
    std::vector<std::string> GetRecentLogs() const;

private:
    std::atomic<bool> busy_{false};
    std::atomic<float> progress_{0.0f};
    std::atomic<bool> indeterminate_{false};

    mutable std::mutex mutex_;
    std::string title_;
    std::string detail_;
    std::deque<std::string> logs_;
    std::vector<std::function<void()>> uiQueue_;

    std::jthread worker_;
};

} // namespace mcl::core
