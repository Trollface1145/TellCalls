cmake_minimum_required(VERSION 3.21)
project(TellUs CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 强制使用 UTF-8 编码编译
if(MSVC)
    add_compile_options(/utf-8)
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} /c65001")
    # 静态链接运行库（生成的 exe 不需要额外依赖 VC++ 运行库）
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(server src/server.cpp)
if(UNIX)
    add_executable(tellus_ubuntu_server src/ubuntu_server.cpp)
    target_link_libraries(tellus_ubuntu_server PRIVATE pthread)
endif()
if(WIN32)
    target_link_libraries(server PRIVATE ws2_32)
else()
    target_link_libraries(server PRIVATE pthread)
endif()

if(WIN32)
    add_executable(client WIN32 src/client.cpp src/client.rc)
    target_link_libraries(client PRIVATE ws2_32 comctl32 gdiplus)
endif()