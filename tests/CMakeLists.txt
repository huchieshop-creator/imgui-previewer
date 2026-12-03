# Host-side tests: the real design/ui code against real Dear ImGui, without a renderer.
#   cmake -S tests -B build-tests -DCMAKE_BUILD_TYPE=Debug
#   cmake --build build-tests -j && ctest --test-dir build-tests --output-on-failure
cmake_minimum_required(VERSION 3.16)
project(previewer_host_tests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PREVIEWER_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" ON)
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/imgui" CACHE PATH "Dear ImGui sources")
set(APP_CPP   "${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/cpp")

set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp)
if(EXISTS ${IMGUI_DIR}/imgui_stacklayout.cpp)
    list(APPEND IMGUI_SOURCES ${IMGUI_DIR}/imgui_stacklayout.cpp)
endif()

add_library(imgui_core STATIC ${IMGUI_SOURCES})
target_include_directories(imgui_core PUBLIC ${IMGUI_DIR})

add_library(previewer_core STATIC ${APP_CPP}/design.cpp ${APP_CPP}/ui.cpp)
target_include_directories(previewer_core PUBLIC ${APP_CPP})
target_link_libraries(previewer_core PUBLIC imgui_core)
if(NOT MSVC)
    target_compile_options(previewer_core PRIVATE -Wall -Wextra -Wshadow)
endif()

if(PREVIEWER_SANITIZE AND NOT MSVC)
    foreach(t imgui_core previewer_core)
        target_compile_options(${t} PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
        target_link_options(${t} PUBLIC -fsanitize=address,undefined)
    endforeach()
endif()

add_executable(host_test host_test.cpp)
target_link_libraries(host_test PRIVATE previewer_core)

# export_check compiles the header that the exporter generates and verifies it reproduces the theme.
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_command(
    OUTPUT ${GEN}/ApplyTheme_Check.h ${GEN}/expected.imtheme
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GEN}
    COMMAND host_test --emit ${GEN}
    DEPENDS host_test)
add_executable(export_check export_check.cpp ${GEN}/ApplyTheme_Check.h)
target_include_directories(export_check PRIVATE ${GEN})
target_compile_definitions(export_check PRIVATE EXPECTED_PATH="${GEN}/expected.imtheme")
target_link_libraries(export_check PRIVATE previewer_core)

enable_testing()
add_test(NAME host_test COMMAND host_test)
add_test(NAME export_check COMMAND export_check)
