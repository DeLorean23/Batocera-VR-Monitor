cmake_minimum_required(VERSION 3.22.1)
project(vrmonitor LANGUAGES C CXX)

find_package(OpenXR REQUIRED CONFIG)

set(GLUE_DIR ${CMAKE_ANDROID_NDK}/sources/android/native_app_glue)

add_library(vrmonitor SHARED main.cpp ${GLUE_DIR}/android_native_app_glue.c)
target_include_directories(vrmonitor PRIVATE ${GLUE_DIR})
target_link_libraries(vrmonitor android log EGL GLESv3 mediandk aaudio OpenXR::openxr_loader)
set_target_properties(vrmonitor PROPERTIES LINK_FLAGS "-u ANativeActivity_onCreate")
