// Copyright 2026 C++11 Timer Library Authors. All rights reserved.

/**
 * @internal
 * @file timer_entry.h
 * @brief 定时器内部数据结构定义。
 *
 * 定义 TimerEntryState，用于最小堆中存储的定时器条目。
 * 本文件不对外公开，仅供 TimerManager 和 TimerHandle 内部使用。
 *
 * @date 2026-07-05
 */

#ifndef TIMER_SRC_TIMER_ENTRY_H_
#define TIMER_SRC_TIMER_ENTRY_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <queue>
#include <vector>

namespace timer {  // NOLINT

/**
 * @internal
 * @brief 定时器条目的共享状态。
 *
 * 使用 std::shared_ptr 管理生命周期，TimerManager 持有 shared_ptr
 * 存储在最小堆中，TimerHandle 持有 weak_ptr 用于查询和取消操作。
 *
 * @note cancelled 为 std::atomic<bool>，支持跨线程无锁取消。
 */
struct TimerEntryState {
    int64_t id;                                              ///< 定时器唯一标识符（自增分配）
    std::chrono::steady_clock::time_point expire_time;      ///< 到期时间点（steady_clock，单调时钟）
    int64_t interval_ms;                                     ///< 定时间隔（毫秒），一次性定时器不使用此字段
    bool repeating;                                          ///< 是否为周期性定时器
    std::function<void()> callback;                          ///< 到期时执行的回调函数
    std::atomic<bool> cancelled;                             ///< 取消标记，原子变量支持无锁跨线程取消
};

/**
 * @internal
 * @brief 最小堆比较器。
 *
 * std::priority_queue 默认为最大堆，通过反向比较实现最小堆语义：
 * 到期时间越早的条目优先级越高。
 */
struct TimerEntryComparator {
    bool operator()(const std::shared_ptr<TimerEntryState>& a,
                    const std::shared_ptr<TimerEntryState>& b) const {
        return a->expire_time > b->expire_time;
    }
};

/// @brief 定时器最小堆类型定义
using TimerHeap = std::priority_queue<
    std::shared_ptr<TimerEntryState>,
    std::vector<std::shared_ptr<TimerEntryState>>,
    TimerEntryComparator>;

}  // namespace timer

#endif  // TIMER_SRC_TIMER_ENTRY_H_
