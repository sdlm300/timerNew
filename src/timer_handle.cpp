// Copyright 2026 C++11 Timer Library Authors. All rights reserved.

/**
 * @file timer_handle.cpp
 * @brief TimerHandle 类成员函数实现。
 *
 * 实现定时器句柄的查询（IsValid、IsActive、RemainingTime）
 * 和取消（Cancel）功能。内部通过 std::weak_ptr 访问共享状态，
 * 所有操作均为线程安全。
 *
 * @date 2026-07-05
 */

#include "timer/timer.h"

#include <utility>

#include "timer_entry.h"  // NOLINT

namespace timer {  // NOLINT

TimerHandle::TimerHandle()
    : state_(), id_(-1) {
}

TimerHandle::TimerHandle(std::weak_ptr<TimerEntryState> state, int64_t id)
    : state_(std::move(state)), id_(id) {
}

bool TimerHandle::IsValid() const {
    return !state_.expired();
}

bool TimerHandle::IsActive() const {
    auto state = state_.lock();
    if (!state) {
        return false;
    }
    // 已取消则不在活跃状态
    if (state->cancelled.load(std::memory_order_acquire)) {
        return false;
    }
    // 非周期性定时器不检查到期时间，因为外部无法确定"已到期但仍在处理中"
    // 的状态。对于周期性定时器，即使到期也会重新入堆，故始终活跃。
    if (state->repeating) {
        return true;
    }
    // 一次性定时器：尚未到期即为活跃
    auto now = std::chrono::steady_clock::now();
    return state->expire_time > now;
}

int64_t TimerHandle::RemainingTime() const {
    auto state = state_.lock();
    if (!state) {
        return -1;
    }
    if (state->cancelled.load(std::memory_order_acquire)) {
        return -1;
    }
    auto now = std::chrono::steady_clock::now();
    if (state->expire_time <= now) {
        return -1;
    }
    auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        state->expire_time - now);
    return remaining.count();
}

void TimerHandle::Cancel() {
    auto state = state_.lock();
    if (!state) {
        return;  // 句柄已失效，安全忽略（幂等）
    }
    // 使用 memory_order_release 确保取消标记对其他线程可见
    state->cancelled.store(true, std::memory_order_release);
}

}  // namespace timer
