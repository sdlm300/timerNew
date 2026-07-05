/**
 * @file basic_usage.cpp
 * @brief C++11 定时器库基本使用示例。
 *
 * 演示一次性定时器、周期性定时器、取消操作和关闭流程。
 *
 * 编译与运行：
 * @code
 *   mkdir build && cd build
 *   cmake .. && cmake --build .
 *   ./basic_usage
 * @endcode
 *
 * @date 2026-07-05
 */

#include <cstdio>
#include <ctime>
#include <string>
#include <thread>

#include "timer/timer.h"

/**
 * @brief 获取当前时间字符串，用于日志输出。
 *
 * @return 格式为 HH:MM:SS 的时间字符串。
 */
std::string NowString() {
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    std::tm tm_now;
    localtime_r(&time_t_now, &tm_now);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
                  tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    return buf;
}

/**
 * @brief 带时间戳的日志输出。
 *
 * @param msg 日志消息。
 */
void Log(const std::string& msg) {
    std::fprintf(stdout, "[%s] %s\n", NowString().c_str(), msg.c_str());
}

int main() {
    Log("=== C++11 定时器库使用示例 ===");

    auto& tm = timer::TimerManager::Instance();

    // --------------------------------------------------------------------
    // 示例 1：一次性定时器
    // --------------------------------------------------------------------
    Log("创建一次性定时器（1 秒后触发）...");
    auto one_shot = tm.Schedule(1000, false, []() {
        Log("一次性定时器触发！(只触发一次)");
    });

    // 查询定时器状态
    Log("一次性定时器状态: " +
        std::string(one_shot.IsActive() ? "活跃" : "非活跃"));
    Log("剩余时间: " + std::to_string(one_shot.RemainingTime()) + " ms");

    // --------------------------------------------------------------------
    // 示例 2：周期性定时器
    // --------------------------------------------------------------------
    Log("创建周期性定时器（每 500ms 触发）...");
    int tick_count = 0;
    auto periodic = tm.Schedule(500, true, [&tick_count]() {
        ++tick_count;
        Log("周期性定时器第 " + std::to_string(tick_count) + " 次触发");
    });

    // --------------------------------------------------------------------
    // 示例 3：等待一会后取消周期性定时器
    // --------------------------------------------------------------------
    Log("运行 3 秒...");
    std::this_thread::sleep_for(std::chrono::seconds(3));

    Log("取消周期性定时器");
    periodic.Cancel();

    // 再等一会验证确实停止了
    Log("等待 1 秒验证定时器已停止...");
    std::this_thread::sleep_for(std::chrono::seconds(1));
    Log("取消后触发次数: " + std::to_string(tick_count));

    // --------------------------------------------------------------------
    // 示例 4：关闭定时器系统
    // --------------------------------------------------------------------
    Log("关闭定时器系统...");
    tm.Shutdown();
    Log("定时器系统已安全关闭");
    Log("=== 示例结束 ===");

    return 0;
}
