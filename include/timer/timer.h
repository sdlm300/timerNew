// Copyright 2026 C++11 Timer Library Authors. All rights reserved.

/**
 * @mainpage C++11 定时器库
 *
 * @section intro_sec 概述
 *
 * 基于 C++11 标准库实现的通用定时器框架，提供一次性定时器和周期性定时器功能。
 * 设计参考 Qt QTimer 的心智模型：单线程事件循环 + 最小堆管理定时器，
 * 使用 std::function 作为回调接口。
 *
 * 特性：
 * - 一次性定时器：设定延迟时间，到期后触发一次回调
 * - 周期性定时器：按固定间隔重复触发回调
 * - 线程安全：可在多线程中创建和取消定时器
 * - 毫秒级精度
 * - 纯 C++11 标准库实现，无外部依赖
 *
 * @section usage_sec 快速上手
 *
 * @code
 *   #include <timer/timer.h>
 *
 *   int main() {
 *       auto& tm = timer::TimerManager::Instance();
 *
 *       // 一次性定时器：1 秒后执行
 *       auto h1 = tm.Schedule(1000, false, [] {
 *           std::cout << "一次性定时器触发!" << std::endl;
 *       });
 *
 *       // 周期性定时器：每 500ms 执行
 *       auto h2 = tm.Schedule(500, true, [] {
 *           std::cout << "周期性定时器触发" << std::endl;
 *       });
 *
 *       std::this_thread::sleep_for(std::chrono::seconds(5));
 *       h2.Cancel();
 *       tm.Shutdown();
 *       return 0;
 *   }
 * @endcode
 *
 * @section design_sec 设计说明
 *
 * - TimerManager 为单例，在构造时启动后台事件循环线程
 * - 所有定时器由统一的最小堆（按到期时间排序）管理
 * - TimerHandle 是轻量值类型，内部使用 std::weak_ptr 引用定时器状态
 * - 取消操作使用原子标记，不阻塞事件循环
 * - 回调在事件循环线程中同步执行
 *
 * @section dep_sec 依赖
 *
 * - C++11 或更高版本
 * - 仅依赖 C++ 标准库
 * - 支持 Linux / macOS / Windows
 */

/**
 * @file timer.h
 * @brief C++11 定时器库公开 API 声明。
 *
 * 提供 TimerHandle（定时器句柄）和 TimerManager（定时器管理器单例）
 * 两个核心类。用户通过 TimerManager::Schedule() 创建定时器，
 * 通过返回的 TimerHandle 进行取消和状态查询。
 *
 * @date 2026-07-05
 */

#ifndef TIMER_INCLUDE_TIMER_TIMER_H_
#define TIMER_INCLUDE_TIMER_TIMER_H_

#include <cstdint>
#include <functional>
#include <memory>

namespace timer {

// 前向声明内部实现结构
struct TimerEntryState;

/**
 * @brief 定时器句柄。
 *
 * 用户持有此句柄对已创建的定时器进行取消和状态查询。
 * TimerHandle 是轻量值类型，可自由拷贝。任一拷贝调用 Cancel()
 * 都会取消同一个定时器。
 *
 * @note 析构不会自动取消定时器。如果不再需要某个定时器，请显式调用
 *       Cancel() 或 Shutdown()。
 * @note 本类线程安全，所有方法均可在任意线程中调用。
 *
 * @see TimerManager::Schedule
 */
class TimerHandle {
 public:
    /**
     * @brief 构造一个无效的空句柄。
     *
     * 空句柄的 IsValid() 返回 false，IsActive() 返回 false，
     * RemainingTime() 返回 -1。Cancel() 为空操作。
     */
    TimerHandle();

    /**
     * @brief 检查句柄是否持有有效的定时器引用。
     *
     * @return true 如果句柄关联的定时器尚未被销毁。
     * @note 即使 IsValid() 返回 true，定时器也可能已经被取消或已到期。
     *       使用 IsActive() 检查定时器是否仍在活跃状态。
     */
    bool IsValid() const;

    /**
     * @brief 检查定时器是否处于活跃状态。
     *
     * 活跃状态定义为：句柄有效、未被取消、且尚未到期。
     * 周期性定时器在每次到期后重新调度，因此只要未被取消就一直活跃。
     *
     * @return true 如果定时器活跃（等待触发中）。
     */
    bool IsActive() const;

    /**
     * @brief 获取定时器的剩余时间（毫秒）。
     *
     * @return 剩余毫秒数。如果句柄无效或定时器已到期则返回 -1。
     * @note 返回值为当前时刻的估算值，实际触发时间受操作系统调度影响。
     */
    int64_t RemainingTime() const;

    /**
     * @brief 取消定时器。
     *
     * 取消后定时器不会再触发回调。对已取消或无效句柄调用 Cancel()
     * 是安全的空操作（幂等）。
     *
     * @note 取消操作通过原子标记实现，不阻塞事件循环，是轻量操作。
     */
    void Cancel();

 private:
    // TimerManager 需要访问私有构造函数以创建有效句柄
    friend class TimerManager;

    /**
     * @internal
     * @brief 使用共享状态和 ID 构造有效句柄。
     *
     * @param state  定时器条目的共享状态（weak_ptr 引用）
     * @param id     定时器唯一标识符
     */
    explicit TimerHandle(std::weak_ptr<TimerEntryState> state, int64_t id);

    std::weak_ptr<TimerEntryState> state_;  ///< 定时器共享状态的弱引用
    int64_t id_;                            ///< 定时器唯一标识符
};

/**
 * @brief 定时器管理器（单例）。
 *
 * 拥有后台事件循环线程和最小堆，负责所有定时器的统一调度。
 * 通过 Instance() 获取全局单例引用。
 *
 * 线程安全：可在多线程环境中同时调用 Schedule()、Cancel()
 * （通过 TimerHandle）和 Shutdown()。
 *
 * @warning 回调在事件循环线程中同步执行，请勿在回调中执行长时间
 *          阻塞操作，否则会延迟其他定时器的触发。
 * @warning 析构时自动调用 Shutdown()，但建议在程序退出前显式调用。
 *
 * 使用示例：
 * @code
 *   auto& tm = TimerManager::Instance();
 *   auto handle = tm.Schedule(1000, false, [] {
 *       std::cout << "1 秒后触发" << std::endl;
 *   });
 *   // ... 其他操作 ...
 *   tm.Shutdown();
 * @endcode
 */
class TimerManager {
 public:
    /**
     * @brief 获取单例实例。
     *
     * 使用 C++11 静态局部变量实现线程安全的懒汉式单例。
     * 首次调用时创建实例并启动后台事件循环线程。
     *
     * @return 全局唯一的 TimerManager 引用。
     */
    static TimerManager& Instance();

    /**
     * @brief 创建并调度一个定时器。
     *
     * 根据参数创建一次性或周期性定时器，将其插入调度队列。
     * 返回 TimerHandle 供用户进行取消和状态查询。
     *
     * @param interval_ms 定时间隔（毫秒）。若 <= 0 则自动钳位到 1ms。
     * @param repeating   true 为周期性定时器，false 为一次性定时器
     * @param callback    到期时执行的回调函数，签名为 void()
     * @return 定时器句柄。若 callback 为 nullptr 或已 Shutdown，
     *         则返回无效句柄（IsValid() == false）。
     *
     * @note 回调在事件循环线程中同步执行，请勿阻塞。
     * @note 一次性定时器触发后句柄变为无效。
     * @note 线程安全，可在任意线程中调用。
     *
     * @see TimerHandle, Cancel
     */
    TimerHandle Schedule(int64_t interval_ms,
                         bool repeating,
                         std::function<void()> callback);

    /**
     * @brief 关闭定时器系统。
     *
     * 停止事件循环线程，清理所有未触发的定时器。
     * 调用后所有现有 TimerHandle 变为无效，Schedule() 返回无效句柄。
     *
     * @note 可重复调用，后续调用为空操作。
     * @note 析构函数会自动调用 Shutdown()。
     * @note 线程安全。
     */
    void Shutdown();

    // 禁止拷贝和移动
    TimerManager(const TimerManager&) = delete;
    TimerManager& operator=(const TimerManager&) = delete;

 private:
    TimerManager();
    ~TimerManager();

    /**
     * @internal
     * @brief 事件循环主函数，在后台线程中运行。
     *
     * 循环执行：等待堆顶到期 → 收集到期定时器 → 释放锁 →
     * 执行回调 → 重组周期性定时器。
     */
    void EventLoop();

    // 使用 Pimpl 惯用法隐藏实现细节
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace timer

#endif  // TIMER_INCLUDE_TIMER_TIMER_H_
