cmake_minimum_required(VERSION 3.10)
project(audioplay LANGUAGES CXX)

# 配置 ROS 消息、JsonCpp 和音频引擎依赖，构建语音播报节点。
# 安装节点、启动文件和配置，录音由车端单独部署。

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(catkin REQUIRED COMPONENTS roscpp roslib common_msgs vda5050_msgs)
find_package(Threads REQUIRED)
find_package(jsoncpp CONFIG REQUIRED)
catkin_package()

# 优先使用指定的 Ekho 开发目录，其次使用已安装的开发文件或本地编译产物。
set(EKHO_SOURCE_DIR "" CACHE PATH "Patched Ekho v8.9 source directory")
set(EKHO_BUILD_DIR "" CACHE PATH "Ekho config.h and libekho.a directory")
if(NOT EKHO_SOURCE_DIR)
    set(ekho_prefix "$ENV{EKHO_PREFIX}")
    if(NOT ekho_prefix)
        set(ekho_prefix "/opt/ekho-8.9")
    endif()
    if(EXISTS "${ekho_prefix}/source/src/ekho.h" OR DEFINED ENV{EKHO_PREFIX})
        set(EKHO_SOURCE_DIR "${ekho_prefix}/source")
        if(NOT EKHO_BUILD_DIR)
            set(EKHO_BUILD_DIR "${ekho_prefix}/lib")
        endif()
    else()
        set(EKHO_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ekho-8.9")
    endif()
endif()
if(NOT EKHO_BUILD_DIR)
    set(EKHO_BUILD_DIR "${EKHO_SOURCE_DIR}")
endif()

add_subdirectory(engine)

# 节点和测试共用相同的策略和调度源码
set(AUDIOPLAY_CORE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Config.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/FaultResolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AnnouncementTable.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/VoicePolicy.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PlaybackScheduler.cpp
)
include_directories(BEFORE include)
include_directories(SYSTEM ${catkin_INCLUDE_DIRS})

add_executable(audioplay_node src/audioplay_node.cpp src/AudioPlay.cpp ${AUDIOPLAY_CORE})
add_dependencies(audioplay_node ${catkin_EXPORTED_TARGETS})
target_link_libraries(audioplay_node PRIVATE
    AudioEngine::audio_engine Threads::Threads jsoncpp_lib ${catkin_LIBRARIES})
target_compile_options(audioplay_node PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(audioplay_node PROPERTIES INSTALL_RPATH "$ORIGIN/..")

install(TARGETS audioplay_node RUNTIME DESTINATION ${CATKIN_PACKAGE_BIN_DESTINATION})
# 开发环境使用源码包内的配置，安装后从 share/audioplay 下查找相同的相对路径。
install(DIRECTORY launch config DESTINATION ${CATKIN_PACKAGE_SHARE_DESTINATION})

# 车端默认跳过整个测试目录，开发时可通过 -DAUDIOPLAY_BUILD_TESTS=ON 单独启用。
option(AUDIOPLAY_BUILD_TESTS "Build AudioPlay tests" OFF)
if(CATKIN_ENABLE_TESTING AND AUDIOPLAY_BUILD_TESTS)
    add_subdirectory(tests)
endif()
