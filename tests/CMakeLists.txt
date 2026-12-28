# 构建并注册播报策略和音频解码测试。
# 可单独启用真实 Ekho 合成测试和隔离的 ROS 话题测试，两者均使用模拟音频输出。

add_executable(audioplay_core_tests core_tests.cpp ${AUDIOPLAY_CORE})
target_include_directories(audioplay_core_tests PRIVATE ../engine/include)
target_compile_definitions(audioplay_core_tests PRIVATE AUDIOPLAY_RECORDINGS_CONFIG="${CMAKE_CURRENT_SOURCE_DIR}/../config/audioplay.json")
target_compile_options(audioplay_core_tests PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(audioplay_core_tests PRIVATE Threads::Threads jsoncpp_lib)
add_test(NAME state_contract COMMAND audioplay_core_tests)
set_tests_properties(state_contract PROPERTIES TIMEOUT 30)

find_path(SNDFILE_INCLUDE_DIR sndfile.h)
find_library(SNDFILE_LIBRARY NAMES sndfile)
find_path(MPG123_INCLUDE_DIR mpg123.h PATH_SUFFIXES x86_64-linux-gnu aarch64-linux-gnu)
find_library(MPG123_LIBRARY NAMES mpg123)
if(NOT SNDFILE_INCLUDE_DIR OR NOT SNDFILE_LIBRARY OR NOT MPG123_INCLUDE_DIR OR NOT MPG123_LIBRARY)
    message(FATAL_ERROR "Audio file tests require libsndfile1-dev and libmpg123-dev")
endif()
add_executable(audioplay_file_tests file_tests.cpp ../engine/src/PlaybackEngine.cpp)
target_include_directories(audioplay_file_tests PRIVATE ../engine/include ../engine/src "${SNDFILE_INCLUDE_DIR}" "${MPG123_INCLUDE_DIR}")
target_compile_definitions(audioplay_file_tests PRIVATE AUDIOPLAY_TEST_AUDIO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_compile_definitions(audioplay_file_tests PRIVATE AUDIOPLAY_RECORDINGS_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_features(audioplay_file_tests PRIVATE cxx_std_11)
target_compile_options(audioplay_file_tests PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(audioplay_file_tests PRIVATE jsoncpp_lib "${SNDFILE_LIBRARY}" "${MPG123_LIBRARY}" Threads::Threads)
add_test(NAME file_and_tts COMMAND audioplay_file_tests)
set_tests_properties(file_and_tts PROPERTIES TIMEOUT 30)
option(AUDIOPLAY_BUILD_BACKEND_TESTS "Test real Ekho with mock output" OFF)
if(AUDIOPLAY_BUILD_BACKEND_TESTS)
    add_executable(audioplay_ekho_tests ekho_tests.cpp ../engine/src/PlaybackEngine.cpp ../engine/src/EkhoBackend.cpp)
    target_include_directories(audioplay_ekho_tests PRIVATE ../engine/include ../engine/src)
    target_compile_definitions(audioplay_ekho_tests PRIVATE AUDIOPLAY_TEST_AUDIO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/audio")
    target_compile_features(audioplay_ekho_tests PRIVATE cxx_std_11)
    target_link_libraries(audioplay_ekho_tests PRIVATE Ekho89 Threads::Threads)
    add_test(NAME real_ekho_mock_output COMMAND audioplay_ekho_tests)
    # 安装后的 Ekho 开发目录仅含头文件，测试数据使用项目随附的语音包。
    set_tests_properties(real_ekho_mock_output PROPERTIES TIMEOUT 45
        ENVIRONMENT "EKHO_DATA_PATH=${CMAKE_CURRENT_SOURCE_DIR}/../third_party/ekho-8.9/ekho-data")
endif()

# 在独立的本地 ROS Master 下测试真实消息和回调，用模拟引擎观察请求。
option(AUDIOPLAY_BUILD_ROS_TESTS "Run isolated ROS topic tests" OFF)
if(AUDIOPLAY_BUILD_ROS_TESTS)
    add_executable(audioplay_mock_node
        mock_engine.cpp ../src/audioplay_node.cpp ../src/AudioPlay.cpp ${AUDIOPLAY_CORE})
    add_dependencies(audioplay_mock_node audioplay_node ${catkin_EXPORTED_TARGETS})
    target_include_directories(audioplay_mock_node PRIVATE ../engine/include)
    target_link_libraries(audioplay_mock_node PRIVATE Threads::Threads jsoncpp_lib ${catkin_LIBRARIES})
    add_test(NAME ros_topics COMMAND "${PYTHON_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/ros_topics.py" $<TARGET_FILE:audioplay_mock_node>)
    set_tests_properties(ros_topics PROPERTIES TIMEOUT 45)
endif()
