#pragma once
// Low-priority background persistence worker for RSSaves.
//
// Keeps heavy post-commit work (world .sav/.xav decompression & SHA-256 mirroring,
// SQLite journal/receipt commits, PreviewRecovery copies, and portable JSON exports)
// completely off the Unreal game thread and native save hooks while preserving strict
// ordering for character writes and bounded coalescing for world mirrors.

#include <Windows.h>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>

namespace saves::native {

class AsyncSaveWorker {
public:
    static constexpr std::size_t MaxQueuedCharacterTasks = 64;

    static AsyncSaveWorker& Shared() {
        static AsyncSaveWorker instance;
        return instance;
    }

    AsyncSaveWorker() = default;
    ~AsyncSaveWorker() { FlushAndStop(); }

    AsyncSaveWorker(const AsyncSaveWorker&) = delete;
    AsyncSaveWorker& operator=(const AsyncSaveWorker&) = delete;

    // Enqueues a post-commit character persistence task in strict FIFO order.
    // Never blocks the caller unless the bounded queue is full (in which case it drains first).
    void EnqueueCharacter(std::function<void()> task) {
        if (!task) return;
        std::unique_lock lock(m_mutex);
        if (m_stopping) {
            lock.unlock();
            try { task(); } catch (...) {}
            return;
        }
        EnsureStartedLocked();
        if (m_characterQueue.size() >= MaxQueuedCharacterTasks) {
            // Bounded backpressure: wait for the worker to drain a slot rather than growing unboundedly.
            m_drained.wait(lock, [&] {
                return m_characterQueue.size() < MaxQueuedCharacterTasks || m_stopping;
            });
            if (m_stopping) {
                lock.unlock();
                try { task(); } catch (...) {}
                return;
            }
        }
        m_characterQueue.push_back(std::move(task));
        m_cv.notify_one();
    }

    // Enqueues a read-only world mirror/backup task, coalescing by slot so at most
    // one pending world snapshot is retained in memory per world slot.
    void EnqueueWorld(std::string slot, std::function<void()> task) {
        if (!task) return;
        std::lock_guard lock(m_mutex);
        if (m_stopping) return;
        EnsureStartedLocked();
        const auto [it, inserted] = m_worldTasks.insert_or_assign(slot, std::move(task));
        if (inserted) m_worldOrder.push_back(std::move(slot));
        m_cv.notify_one();
    }

    // Blocks only until all currently queued & in-flight character tasks finish.
    // Fast-path: returns immediately with zero contention when nothing is pending.
    void FlushCharacter() {
        if (!m_started.load(std::memory_order_acquire)) return;
        std::unique_lock lock(m_mutex);
        m_drained.wait(lock, [&] {
            return m_characterQueue.empty() && !m_runningCharacter;
        });
    }

    // Blocks until all queued character and world tasks complete (used by tests & shutdown).
    void FlushAll() {
        if (!m_started.load(std::memory_order_acquire)) return;
        std::unique_lock lock(m_mutex);
        m_drained.wait(lock, [&] {
            return m_characterQueue.empty() && m_worldOrder.empty()
                && !m_runningCharacter && !m_runningWorld;
        });
    }

    // Drains all queued tasks cleanly and joins the worker thread (safe to call repeatedly).
    void FlushAndStop() {
        std::thread worker;
        {
            std::lock_guard lock(m_mutex);
            if (!m_worker.joinable()) {
                m_stopping = false;
                return;
            }
            m_stopping = true;
            m_cv.notify_all();
            worker = std::move(m_worker);
        }
        if (worker.joinable()) worker.join();
        {
            std::lock_guard lock(m_mutex);
            m_stopping = false;
            m_started.store(false, std::memory_order_release);
        }
    }

private:
    void EnsureStartedLocked() {
        if (m_worker.joinable()) return;
        m_stopping = false;
        m_worker = std::thread([this] { Run(); });
        m_started.store(true, std::memory_order_release);
    }

    void Run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            std::function<void()> task;
            bool isCharacter = false;
            {
                std::unique_lock lock(m_mutex);
                m_cv.wait(lock, [&] {
                    return !m_characterQueue.empty() || !m_worldOrder.empty() || m_stopping;
                });
                if (!m_characterQueue.empty()) {
                    task = std::move(m_characterQueue.front());
                    m_characterQueue.pop_front();
                    m_runningCharacter = true;
                    isCharacter = true;
                } else if (!m_worldOrder.empty()) {
                    const auto slot = std::move(m_worldOrder.front());
                    m_worldOrder.pop_front();
                    if (auto it = m_worldTasks.find(slot); it != m_worldTasks.end()) {
                        task = std::move(it->second);
                        m_worldTasks.erase(it);
                        m_runningWorld = true;
                    }
                } else if (m_stopping) {
                    return;
                }
            }
            if (task) {
                try { task(); } catch (...) {}
            }
            {
                std::lock_guard lock(m_mutex);
                if (isCharacter) m_runningCharacter = false;
                else m_runningWorld = false;
                m_drained.notify_all();
            }
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::condition_variable m_drained;
    std::deque<std::function<void()>> m_characterQueue;
    std::deque<std::string> m_worldOrder;
    std::unordered_map<std::string, std::function<void()>> m_worldTasks;
    std::thread m_worker;
    std::atomic<bool> m_started{false};
    bool m_runningCharacter{false};
    bool m_runningWorld{false};
    bool m_stopping{false};
};

} // namespace saves::native
