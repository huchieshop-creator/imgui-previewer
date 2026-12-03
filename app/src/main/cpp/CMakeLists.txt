cmake_minimum_required(VERSION 3.22.1)
project(imguipreviewer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Dear ImGui sources. Defaults to the copy vendored in third_party/imgui; override to build against another checkout.
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../third_party/imgui" CACHE PATH "Dear ImGui sources")
if(NOT EXISTS "${IMGUI_DIR}/imgui.cpp")
    message(FATAL_ERROR "Dear ImGui not found at ${IMGUI_DIR} (set -DIMGUI_DIR=...)")
endif()

set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_android.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)
# The vendored copy comes from a fork that adds a stack-layout module which imgui.cpp calls into.
if(EXISTS "${IMGUI_DIR}/imgui_stacklayout.cpp")
    list(APPEND IMGUI_SOURCES ${IMGUI_DIR}/imgui_stacklayout.cpp)
endif()

# The library name must match <meta-data android.app.lib_name> in AndroidManifest.xml.
add_library(imguipreviewer SHARED
    main.cpp
    ui.cpp
    design.cpp
    ${IMGUI_SOURCES}
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)

# NativeActivity looks up ANativeActivity_onCreate; keep it from being stripped (same flag as imgui's example).
set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate")

target_compile_definitions(imguipreviewer PRIVATE IMGUI_IMPL_OPENGL_ES3)

target_include_directories(imguipreviewer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${ANDROID_NDK}/sources/android/native_app_glue)

# 16 KB page alignment: required to load on devices running with 16 KB memory pages.
target_link_options(imguipreviewer PRIVATE -Wl,-z,max-page-size=16384)

target_link_libraries(imguipreviewer PRIVATE android EGL GLESv3 log)
