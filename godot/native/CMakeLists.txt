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
# The world core links the release godot-cpp library. tools/build_native.sh
# also configures a second build folder with -DGODOTCPP_TARGET=template_debug
# to build the debug godot-cpp library that the train core needs.
set(GODOTCPP_TARGET "template_release" CACHE STRING "godot-cpp target")
add_subdirectory(third_party/godot-cpp EXCLUDE_FROM_ALL)

# Lineside builder (level crossings + stations) from godot/lineside and the
# small part of the data layer it shares (string helpers). The bridge file
# supplies a PROJ-free ow::Projection with the world core's local metric.
set(OW_LINESIDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../lineside")
set(OW_SCENERY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../scenery")
set(OW_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../data")
add_library(ow_native SHARED
    src/ow_core.cpp
    src/ow_gdext.cpp
    src/ow_map.cpp
    src/ow_map_gdext.cpp
    src/ow_nwr.cpp
    src/ow_nwr_gdext.cpp
    src/ow_lineside_bridge.cpp
    ${OW_DATA_DIR}/third_party/miniz/miniz.c
    ${OW_DATA_DIR}/third_party/miniz/miniz_tdef.c
    ${OW_DATA_DIR}/third_party/miniz/miniz_tinfl.c
    ${OW_DATA_DIR}/third_party/miniz/miniz_zip.c
    ${OW_LINESIDE_DIR}/src/lineside.cpp
    ${OW_LINESIDE_DIR}/src/crossings.cpp
    ${OW_LINESIDE_DIR}/src/stations.cpp
    ${OW_LINESIDE_DIR}/src/mesh.cpp
    ${OW_SCENERY_DIR}/src/parse.cpp
    ${OW_SCENERY_DIR}/src/scenery.cpp
    ${OW_SCENERY_DIR}/src/buildings.cpp
    ${OW_SCENERY_DIR}/src/vegetation.cpp
    ${OW_SCENERY_DIR}/src/items.cpp
    ${OW_SCENERY_DIR}/src/catenary.cpp
    ${OW_SCENERY_DIR}/src/water_roads.cpp
    ${OW_SCENERY_DIR}/src/roads.cpp
    ${OW_SCENERY_DIR}/src/structures.cpp
    ${OW_DATA_DIR}/src/util.cpp
)
target_include_directories(ow_native PRIVATE
    src
    ${OW_LINESIDE_DIR}/include
    ${OW_SCENERY_DIR}/include
    ${OW_DATA_DIR}/include
    ${OW_DATA_DIR}/src
    ${OW_DATA_DIR}/third_party
    ${OW_DATA_DIR}/third_party/nlohmann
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

# DEM edge/fallback unit test (pure C++, no Godot library).
enable_testing()
add_executable(ow_dem_test tests/test_dem.cpp)
target_include_directories(ow_dem_test PRIVATE src)
target_compile_options(ow_dem_test PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
add_test(NAME ow_dem_test COMMAND ow_dem_test)
