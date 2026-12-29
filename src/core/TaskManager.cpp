#include "core/TaskManager.h"
#include "i18n/I18n.h"

#include <algorithm>

namespace mcl::core {

TaskManager::~TaskManager() {
    WaitAndShutdown();
}

bool TaskManager::StartTask(const std::string& title,
                            std::function<void(TaskManager&, std::stop_token)> fn) {
    if (busy_.load(std::memory_order_acquire)) {
        return false;
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    {
        std::lock_guard lock(mutex_);
        title_ = title;
        detail_.clear();
    }
    progress_.store(0.0f, std::memory_order_release);
    indeterminate_.store(true, std::memory_order_release);
    busy_.store(true, std::memory_order_release);

    worker_ = std::jthread([this, func = std::move(fn)](std::stop_token st) {
        try {
            func(*this, st);
        } catch (const std::exception& e) {
            Log(std::string(i18n::Tr("Ошибка задачи: ", "Task error: ")) + e.what());
        } catch (...) {
            Log(i18n::Tr("Неизвестная ошибка в фоновой задаче", "Unknown background task error"));
        }
        busy_.store(false, std::memory_order_release);
        indeterminate_.store(false, std::memory_order_release);
    });
    return true;
}

void TaskManager::SetProgress(float value, const std::string& detail) {
    progress_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_release);
    indeterminate_.store(false, std::memory_order_release);
    if (!detail.empty()) {
        std::lock_guard lock(mutex_);
        detail_ = detail;
    }
}

void TaskManager::SetIndeterminate(bool indet, const std::string& detail) {
    indeterminate_.store(indet, std::memory_order_release);
    if (!detail.empty()) {
        std::lock_guard lock(mutex_);
        detail_ = detail;
    }
}

void TaskManager::Log(const std::string& line) {
    std::lock_guard lock(mutex_);
    logs_.push_back(line);
    while (logs_.size() > 150) {
        logs_.pop_front();
    }
}

void TaskManager::PostUiEvent(std::function<void()> cb) {
    if (!cb) return;
    std::lock_guard lock(mutex_);
    uiQueue_.push_back(std::move(cb));
}

void TaskManager::DrainUiEvents() {
    std::vector<std::function<void()>> pending;
    {
        std::lock_guard lock(mutex_);
        pending.swap(uiQueue_);
    }
    for (auto& cb : pending) {
        if (cb) cb();
    }
}

void TaskManager::Cancel() {
    if (worker_.joinable()) {
        worker_.request_stop();
    }
}

void TaskManager::WaitAndShutdown() {
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    DrainUiEvents();
}

TaskSnapshot TaskManager::Snapshot() const {
    TaskSnapshot snap;
    snap.busy = busy_.load(std::memory_order_acquire);
    snap.progress = progress_.load(std::memory_order_acquire);
    snap.indeterminate = indeterminate_.load(std::memory_order_acquire);
    std::lock_guard lock(mutex_);
    snap.title = title_;
    snap.detail = detail_;
    return snap;
}

std::vector<std::string> TaskManager::GetRecentLogs() const {
    std::lock_guard lock(mutex_);
    return {logs_.begin(), logs_.end()};
}

} // namespace mcl::core
