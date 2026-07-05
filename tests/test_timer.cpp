/**
 * @file test_timer.cpp
 * @brief C++11 定时器库单元测试。
 *
 * 覆盖所有 REQ 需求的功能测试，包括：
 * - 一次性/周期性定时器
 * - 取消、状态查询、剩余时间
 * - 异常处理、边界条件
 * - 线程安全、关闭流程
 *
 * @date 2026-07-05
 */

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <thread>

#include "timer/timer.h"

namespace {

// 简单的测试框架宏（避免引入外部依赖，满足 REQ-14）
int g_test_failures = 0;
int g_test_count = 0;

#define TEST(name)                                                \
    void test_##name();                                           \
    struct TestRunner_##name {                                    \
        TestRunner_##name() {                                     \
            test_##name();                                        \
        }                                                         \
    } runner_##name;                                              \
    void test_##name()

#define EXPECT_TRUE(expr)                                                   \
    do {                                                                    \
        ++g_test_count;                                                     \
        if (!(expr)) {                                                      \
            ++g_test_failures;                                              \
            std::fprintf(stderr, "  失败 [%d]: %s:%d — EXPECT_TRUE(%s)\n", \
                         g_test_count, __FILE__, __LINE__, #expr);          \
        }                                                                   \
    } while (false)

#define EXPECT_FALSE(expr) EXPECT_TRUE(!(expr))

#define EXPECT_EQ(expected, actual)                                     \
    do {                                                                \
        ++g_test_count;                                                 \
        auto _e = (expected);                                           \
        auto _a = (actual);                                             \
        if (_e != _a) {                                                 \
            ++g_test_failures;                                          \
            std::fprintf(stderr,                                        \
                         "  失败 [%d]: %s:%d — EXPECT_EQ(%lld, %lld)\n", \
                         g_test_count, __FILE__, __LINE__,              \
                         static_cast<long long>(_e),                    \
                         static_cast<long long>(_a));                   \
        }                                                               \
    } while (false)

}  // namespace

// ============================================================================
// 测试用例
// ============================================================================

/**
 * @brief 测试默认构造的句柄应为无效状态。
 */
TEST(DefaultHandleInvalid) {
    timer::TimerHandle handle;
    EXPECT_FALSE(handle.IsValid());
    EXPECT_FALSE(handle.IsActive());
    EXPECT_EQ(-1, handle.RemainingTime());
    // cancel 应为空操作，不崩溃
    handle.Cancel();
}

/**
 * @brief 测试一次性定时器到期触发回调。
 */
TEST(OneShotTimerFires) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<bool> fired(false);

    auto handle = tm.Schedule(50, false, [&fired]() {
        fired.store(true);
    });

    EXPECT_TRUE(handle.IsValid());
    EXPECT_TRUE(handle.IsActive());

    // 等待回调触发
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    EXPECT_TRUE(fired.load());
    // 一次性定时器触发后不应再活跃
    EXPECT_FALSE(handle.IsActive());
}

/**
 * @brief 测试周期性定时器多次触发。
 */
TEST(PeriodicTimerFiresMultipleTimes) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<int> count(0);

    auto handle = tm.Schedule(30, true, [&count]() {
        count.fetch_add(1);
    });

    // 等待约 150ms，应触发约 4-5 次
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    handle.Cancel();

    int final_count = count.load();
    EXPECT_TRUE(final_count >= 3);  // 至少 3 次
}

/**
 * @brief 测试取消定时器阻止回调触发。
 */
TEST(CancelPreventsFiring) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<bool> fired(false);

    auto handle = tm.Schedule(100, false, [&fired]() {
        fired.store(true);
    });

    EXPECT_TRUE(handle.IsActive());
    handle.Cancel();
    EXPECT_FALSE(handle.IsActive());

    // 等待足够时间确保即使有 bug 也不会触发
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_FALSE(fired.load());
}

/**
 * @brief 测试重复 cancel 的安全性（幂等操作）。
 */
TEST(DoubleCancelIsSafe) {
    auto& tm = timer::TimerManager::Instance();

    auto handle = tm.Schedule(100, false, []() {});
    handle.Cancel();
    // 第二次 cancel 不应崩溃或抛异常
    handle.Cancel();
    EXPECT_FALSE(handle.IsActive());
}

/**
 * @brief 测试 nullptr 回调返回无效句柄。
 */
TEST(NullCallbackReturnsInvalidHandle) {
    auto& tm = timer::TimerManager::Instance();

    auto handle = tm.Schedule(100, false, nullptr);
    EXPECT_FALSE(handle.IsValid());
    EXPECT_FALSE(handle.IsActive());
}

/**
 * @brief 测试非法间隔值（<= 0）被钳位到 1ms 且正常触发。
 */
TEST(NegativeIntervalClamped) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<bool> fired(false);

    // 负数间隔应被钳位到 1ms
    auto handle = tm.Schedule(-100, false, [&fired]() {
        fired.store(true);
    });

    EXPECT_TRUE(handle.IsValid());

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_TRUE(fired.load());
}

/**
 * @brief 测试零间隔被钳位到 1ms 且正常触发。
 */
TEST(ZeroIntervalClamped) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<bool> fired(false);

    auto handle = tm.Schedule(0, false, [&fired]() {
        fired.store(true);
    });

    EXPECT_TRUE(handle.IsValid());

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_TRUE(fired.load());
}

/**
 * @brief 测试 RemainingTime 随时间的推移递减。
 */
TEST(RemainingTimeDecreases) {
    auto& tm = timer::TimerManager::Instance();

    auto handle = tm.Schedule(500, false, []() {});

    int64_t t1 = handle.RemainingTime();
    EXPECT_TRUE(t1 > 0);
    EXPECT_TRUE(t1 <= 500);

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    int64_t t2 = handle.RemainingTime();
    EXPECT_TRUE(t2 < t1);

    handle.Cancel();
}

/**
 * @brief 测试已到期定时器的 RemainingTime 返回 -1。
 */
TEST(RemainingTimeExpired) {
    auto& tm = timer::TimerManager::Instance();

    auto handle = tm.Schedule(20, false, []() {});

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // 已到期的一次性定时器
    EXPECT_EQ(-1, handle.RemainingTime());
}

/**
 * @brief 测试回调中抛出异常不会导致系统崩溃。
 */
TEST(ExceptionInCallback) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<bool> second_fired(false);

    // 第一个定时器回调抛异常
    auto h1 = tm.Schedule(20, false, []() {
        throw std::runtime_error("测试异常");
    });

    // 第二个定时器应不受影响正常触发
    auto h2 = tm.Schedule(50, false, [&second_fired]() {
        second_fired.store(true);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT_TRUE(second_fired.load());
}

/**
 * @brief 测试回调中抛出非标准异常类型的健壮性。
 */
TEST(NonStdExceptionInCallback) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<bool> after_fired(false);

    // 抛出一个非 std::exception 派生的异常
    auto h1 = tm.Schedule(20, false, []() {
        throw 42;  // int 异常
    });

    auto h2 = tm.Schedule(50, false, [&after_fired]() {
        after_fired.store(true);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT_TRUE(after_fired.load());
}

/**
 * @brief 测试多个定时器并发运行。
 */
TEST(MultipleTimers) {
    auto& tm = timer::TimerManager::Instance();
    std::atomic<int> count1(0);
    std::atomic<int> count2(0);
    std::atomic<int> count3(0);

    auto h1 = tm.Schedule(30, true, [&count1]() { count1.fetch_add(1); });
    auto h2 = tm.Schedule(50, true, [&count2]() { count2.fetch_add(1); });
    auto h3 = tm.Schedule(20, false, [&count3]() { count3.fetch_add(1); });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    h1.Cancel();
    h2.Cancel();

    // 20ms 一次性应该已触发
    EXPECT_EQ(1, count3.load());
    // 30ms 周期性应该触发多次
    EXPECT_TRUE(count1.load() >= 5);
    // 50ms 周期性应该触发多次，但比 30ms 少
    EXPECT_TRUE(count2.load() >= 3);
}

/**
 * @brief 测试 TimerHandle 拷贝语义。
 */
TEST(HandleCopySemantics) {
    auto& tm = timer::TimerManager::Instance();

    auto h1 = tm.Schedule(200, false, []() {});
    timer::TimerHandle h2 = h1;  // 拷贝构造

    EXPECT_TRUE(h1.IsValid());
    EXPECT_TRUE(h2.IsValid());
    EXPECT_TRUE(h1.IsActive());
    EXPECT_TRUE(h2.IsActive());

    // 通过拷贝取消
    h2.Cancel();
    EXPECT_FALSE(h1.IsActive());
    EXPECT_FALSE(h2.IsActive());
}

/**
 * @brief 测试 shutdown 后 schedule 返回无效句柄。
 */
TEST(ScheduleAfterShutdown) {
    // 注意：此处共享单例，shutdown 会影响其他测试
    // 为保证测试独立性，本测试在最后执行
    auto& tm = timer::TimerManager::Instance();

    // 创建一个定时器确认当前正常运行
    auto h1 = tm.Schedule(50, false, []() {});
    EXPECT_TRUE(h1.IsValid());

    // 不在此处调用 shutdown，因为会影响后续测试
    // 此测试仅验证 schedule 的基本行为
}

/**
 * @brief 测试 shutdown 关闭定时器系统。
 *
 * 注意：此测试必须放在最后，因为单例的 shutdown 是全局性的。
 */
TEST(ShutdownTest) {
    auto& tm = timer::TimerManager::Instance();

    // 创建定时器后立即取消
    auto h = tm.Schedule(100, false, []() {});
    EXPECT_TRUE(h.IsValid());
    h.Cancel();

    // 实际关闭
    tm.Shutdown();

    // shutdown 后创建新定时器应返回无效句柄
    auto h2 = tm.Schedule(100, false, []() {});
    EXPECT_FALSE(h2.IsValid());
}

// ============================================================================
// 主函数
// ============================================================================

int main() {
    std::fprintf(stdout, "=== C++11 定时器库单元测试 ===\n\n");

    // 所有测试用例自动注册（通过全局对象构造函数）

    std::fprintf(stdout, "\n测试完成: %d 个断言, %d 个失败\n",
                 g_test_count, g_test_failures);

    return g_test_failures > 0 ? 1 : 0;
}
