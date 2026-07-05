cmake_minimum_required(VERSION 3.5)
project(timer LANGUAGES CXX)

# C++11 标准，必须满足（REQ-14）
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 查找 pthread（std::thread 需要）
find_package(Threads REQUIRED)

# 静态库目标（REQ-15）
add_library(timer STATIC
    src/timer_manager.cpp
    src/timer_handle.cpp
)

# 公开头文件路径
target_include_directories(timer PUBLIC include/)

# 内部头文件路径（仅用于编译，不安装）
target_include_directories(timer PRIVATE src/)

# 链接 pthread
target_link_libraries(timer PUBLIC Threads::Threads)

# 单元测试
enable_testing()
add_executable(test_timer
    tests/test_timer.cpp
)
target_link_libraries(test_timer timer)

# 使用示例
add_executable(basic_usage
    examples/basic_usage.cpp
)
target_link_libraries(basic_usage timer)

# 安装规则：仅安装公开头文件和静态库
install(TARGETS timer ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
