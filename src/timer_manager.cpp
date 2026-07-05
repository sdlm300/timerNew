// Copyright 2026 C++11 Timer Library Authors. All rights reserved.

/**
 * @file timer_manager.cpp
 * @brief TimerManager 单例类实现。
 *
 * 实现定时器管理器的核心功能：后台事件循环线程、最小堆调度、
 * Schedule() 接口和 Shutdown() 安全关闭流程。
 *
 * 事件循环算法：
 * 1. 获取锁，取堆顶（最近到期的定时器）
 * 2. condition_variable::wait_until 等待到期或新定时器插入
 * 3. 收集所有到期定时器，释放锁
 * 4. 执行回调（try/catch 保护），周期定时器重新入堆
 * 5. 循环
 *
 * @date 2026-07-05
 */

#include "timer/timer.h"

#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "timer_entry.h"  // NOLINT

namespace timer {  // NOLINT

// ============================================================================
// TimerManager::Impl — Pimpl 实现，隐藏所有内部细节（REQ-13）
// ============================================================================

/// @internal TimerManager 的私有实现结构
struct TimerManager::Impl {
    TimerHeap heap;                     ///< 定时器最小堆（按到期时间升序）
    std::mutex mutex;                   ///< 保护堆和内部状态的互斥锁
    std::condition_variable cv;         ///< 条件变量，用于事件循环等待和唤醒
    std::thread event_loop_thread;      ///< 事件循环后台线程
    std::atomic<bool> shutdown;         ///< 关闭标记，CAS 保证幂等
    std::atomic<int64_t> next_id;       ///< 定时器 ID 自增分配器

    Impl() : shutdown(false), next_id(1) {}
};

// ============================================================================
// TimerManager 构造与析构
// ============================================================================

TimerManager::TimerManager()
    : impl_(new Impl()) {
    // 启动后台事件循环线程
    impl_->event_loop_thread = std::thread(&TimerManager::EventLoop, this);
}

TimerManager::~TimerManager() {
    Shutdown();
}

// ============================================================================
// 公开 API
// ============================================================================

TimerManager& TimerManager::Instance() {
    // C++11 保证静态局部变量初始化的线程安全性
    static TimerManager instance;
    return instance;
}

TimerHandle TimerManager::Schedule(int64_t interval_ms,
                                   bool repeating,
                                   std::function<void()> callback) {
    // 防御：空回调直接返回无效句柄（DES-08）
    if (!callback) {
        return TimerHandle();
    }

    // 已关闭则拒绝新定时器
    if (impl_->shutdown.load(std::memory_order_acquire)) {
        return TimerHandle();
    }

    // 钳位：非法间隔值钳位到 1ms（DES-08）
    if (interval_ms <= 0) {
        interval_ms = 1;
    }

    // 分配定时器 ID
    int64_t timer_id = impl_->next_id.fetch_add(1, std::memory_order_relaxed);

    // 创建共享状态
    auto state = std::make_shared<TimerEntryState>();
    state->id = timer_id;
    state->expire_time = std::chrono::steady_clock::now()
        + std::chrono::milliseconds(interval_ms);
    state->interval_ms = interval_ms;
    state->repeating = repeating;
    state->callback = std::move(callback);
    state->cancelled.store(false, std::memory_order_release);

    // 插入最小堆并唤醒事件循环
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->heap.push(state);
    }
    impl_->cv.notify_one();

    return TimerHandle(state, timer_id);
}

void TimerManager::Shutdown() {
    // 检查是否已经关闭
    bool expected = false;
    if (!impl_->shutdown.compare_exchange_strong(expected, true,
                                                  std::memory_order_acq_rel)) {
        return;  // 已关闭，幂等返回
    }

    // 唤醒事件循环使其退出
    impl_->cv.notify_all();

    // 等待事件循环线程结束
    if (impl_->event_loop_thread.joinable()) {
        impl_->event_loop_thread.join();
    }

    // 清空堆（释放所有 shared_ptr，使得现有 TimerHandle 失效）
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        while (!impl_->heap.empty()) {
            impl_->heap.pop();
        }
    }
}

// ============================================================================
// 事件循环（DES-03）
// ============================================================================

void TimerManager::EventLoop() {
    while (!impl_->shutdown.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> lock(impl_->mutex);

        // 步骤 1：等待堆顶到期时间或被新定时器插入/关闭唤醒
        if (impl_->heap.empty()) {
            // 堆为空，无限等待直到有新定时器或关闭
            impl_->cv.wait(lock, [this]() {
                return impl_->shutdown.load(std::memory_order_acquire)
                    || !impl_->heap.empty();
            });
        } else {
            auto next_expire = impl_->heap.top()->expire_time;
            impl_->cv.wait_until(lock, next_expire, [this, next_expire]() {
                // 被唤醒的条件：关闭、有新定时器（堆顶变了）、或已超时
                return impl_->shutdown.load(std::memory_order_acquire)
                    || impl_->heap.empty()
                    || impl_->heap.top()->expire_time < next_expire;
            });
        }

        // 检查是否需要退出
        if (impl_->shutdown.load(std::memory_order_acquire)) {
            break;
        }

        // 步骤 2：收集所有到期定时器
        auto now = std::chrono::steady_clock::now();
        std::vector<std::shared_ptr<TimerEntryState>> expired;
        while (!impl_->heap.empty() && impl_->heap.top()->expire_time <= now) {
            expired.push_back(impl_->heap.top());
            impl_->heap.pop();
        }

        // 步骤 3：释放锁后处理回调（避免回调中 Schedule()/Cancel() 死锁）
        lock.unlock();

        // 步骤 4：逐一处理到期定时器
        for (auto& entry : expired) {
            // 惰性清理：跳过已取消的定时器
            if (entry->cancelled.load(std::memory_order_acquire)) {
                continue;
            }

            // 执行回调，捕获异常防止崩溃（DES-08）
            try {
                entry->callback();
            } catch (const std::exception& e) {
                std::fprintf(stderr, "[timer] 回调异常: %s\n", e.what());
            } catch (...) {
                std::fprintf(stderr, "[timer] 回调异常: 未知异常\n");
            }

            // 周期性定时器：重新计算到期时间并入堆（避免频率漂移）
            if (entry->repeating
                && !entry->cancelled.load(std::memory_order_acquire)) {
                entry->expire_time +=
                    std::chrono::milliseconds(entry->interval_ms);
                std::lock_guard<std::mutex> relock(impl_->mutex);
                impl_->heap.push(entry);
            }
            // 一次性定时器：shared_ptr 在此析构，TimerHandle 的 weak_ptr 自动失效
        }
    }
}

}  // namespace timer
