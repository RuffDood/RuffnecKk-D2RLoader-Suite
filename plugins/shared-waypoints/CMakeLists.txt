if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkSharedWaypoints LANGUAGES CXX RC)
    include(CTest)
    add_subdirectory(../../third_party/PluginSDK "${CMAKE_BINARY_DIR}/_deps/PluginSDK")
endif()

if(NOT TARGET tomlplusplus::tomlplusplus)
    include(FetchContent)
    set(TOMLPLUSPLUS_BUILD_TESTS OFF CACHE BOOL "")
    set(TOMLPLUSPLUS_BUILD_EXAMPLES OFF CACHE BOOL "")
    FetchContent_Declare(tomlplusplus
        GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
        GIT_TAG v3.4.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(tomlplusplus)
endif()

add_library(ruffneckk_shared_waypoints_options INTERFACE)
target_compile_features(ruffneckk_shared_waypoints_options INTERFACE cxx_std_20)
target_compile_definitions(ruffneckk_shared_waypoints_options INTERFACE
    SHARED_WAYPOINTS_GENERAL
    SHARED_WAYPOINTS_VERSION="1.0.0"
)
target_include_directories(ruffneckk_shared_waypoints_options SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/../larzuk-sockets/third_party"
)
target_link_libraries(ruffneckk_shared_waypoints_options INTERFACE
    D2RLPlugin::D2RLPlugin tomlplusplus::tomlplusplus shell32 ole32 uuid
)
if(MSVC)
    target_compile_options(ruffneckk_shared_waypoints_options INTERFACE
        "$<$<COMPILE_LANGUAGE:CXX>:/W4;/WX;/permissive-;/utf-8>"
    )
    target_link_options(ruffneckk_shared_waypoints_options INTERFACE /Brepro)
endif()

add_library(ruffneckk_shared_waypoints SHARED
    src/plugin.cpp
    src/waypoint_store.cpp
    src/plugin.rc
)
target_link_libraries(ruffneckk_shared_waypoints PRIVATE ruffneckk_shared_waypoints_options)
set_target_properties(ruffneckk_shared_waypoints PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-shared-waypoints"
    PREFIX ""
)

if(BUILD_TESTING)
    add_executable(ruffneckk_shared_waypoints_tests
        tests/waypoint_interaction_tests.cpp
        tests/waypoint_policy_tests.cpp
        src/waypoint_store.cpp
    )
    target_include_directories(ruffneckk_shared_waypoints_tests PRIVATE src)
    target_link_libraries(ruffneckk_shared_waypoints_tests PRIVATE ruffneckk_shared_waypoints_options)
    add_test(NAME ruffneckk.shared-waypoints.interaction COMMAND ruffneckk_shared_waypoints_tests)
endif()
