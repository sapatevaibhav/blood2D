cmake_minimum_required(VERSION 3.22.1)
project(blood2d_jni LANGUAGES CXX)

option(BLOOD2D_ENABLE_VULKAN "Compile the Vulkan 1.1+ backend" ON)
option(BLOOD2D_VK_PRESENT_FIFO "Prefer VK_PRESENT_MODE_FIFO_KHR over MAILBOX" OFF)

set(BLOOD_GAME_SO "${CMAKE_CURRENT_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libblood_game.so")
if(NOT EXISTS "${BLOOD_GAME_SO}")
    message(FATAL_ERROR "Missing ${BLOOD_GAME_SO}. Run tools/build-blood-android.sh <game-dir> first.")
endif()

set(GENERATED_HEADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../generated")
if(NOT EXISTS "${GENERATED_HEADER_DIR}/game.h")
    message(FATAL_ERROR "Missing ${GENERATED_HEADER_DIR}/game.h. Run tools/build-blood-android.sh <game-dir> first.")
endif()

add_library(blood_game SHARED IMPORTED)
set_target_properties(blood_game PROPERTIES IMPORTED_LOCATION "${BLOOD_GAME_SO}")

set(JNI_SOURCES game_jni.cpp audio_aaudio.cpp)
set(JNI_LIBS blood_game aaudio log)

if(BLOOD2D_ENABLE_VULKAN)
    if(NOT EXISTS "${GENERATED_HEADER_DIR}/vulkan_shaders.h")
        message(FATAL_ERROR "Missing ${GENERATED_HEADER_DIR}/vulkan_shaders.h. Run tools/build-blood-android.sh <game-dir> first.")
    endif()
    list(APPEND JNI_SOURCES vulkan_backend.cpp)
    list(APPEND JNI_LIBS vulkan android)
endif()

add_library(blood2d_jni SHARED ${JNI_SOURCES})
target_include_directories(blood2d_jni PRIVATE "${GENERATED_HEADER_DIR}")
target_compile_options(blood2d_jni PRIVATE -std=c++17 -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
if(BLOOD2D_VK_PRESENT_FIFO)
    target_compile_definitions(blood2d_jni PRIVATE BLOOD2D_VK_PRESENT_FIFO=1)
endif()
target_link_options(blood2d_jni PRIVATE "-Wl,-z,max-page-size=16384")
target_link_libraries(blood2d_jni ${JNI_LIBS})
