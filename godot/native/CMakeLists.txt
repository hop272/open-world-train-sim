cmake_minimum_required(VERSION 3.17)
project(ow_native LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# godot-cpp is fetched by tools/get_godot_cpp.sh into third_party/godot-cpp.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/godot-cpp/CMakeLists.txt")
    message(FATAL_ERROR "godot-cpp is missing. Run godot/tools/get_godot_cpp.sh first.")
endif()
set(GODOTCPP_TARGET "template_release" CACHE STRING "godot-cpp target" FORCE)
add_subdirectory(third_party/godot-cpp EXCLUDE_FROM_ALL)

add_library(ow_native SHARED
    src/ow_core.cpp
    src/ow_gdext.cpp
)
target_include_directories(ow_native PRIVATE
    src
    ${CMAKE_CURRENT_BINARY_DIR}/third_party/godot-cpp/gen/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/godot-cpp/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/godot-cpp/gdextension
)
target_link_libraries(ow_native PRIVATE godot-cpp)
target_compile_options(ow_native PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
set_target_properties(ow_native PROPERTIES
    OUTPUT_NAME "ow_native"
    PREFIX "lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../bin"
)
