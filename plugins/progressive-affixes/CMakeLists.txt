if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkProgressiveAffixes LANGUAGES CXX RC)
    include(CTest)
    add_subdirectory(../../third_party/PluginSDK-v0.6.0 "${CMAKE_BINARY_DIR}/_deps/PluginSDK-v0.6.0")
    add_subdirectory(../../common "${CMAKE_BINARY_DIR}/_deps/common")
endif()

# The default config is compiled in as a string and written with EnsureConfig, not embedded with
# d2rlplugin_embed_config: D2RLoader 1.4.2 appends the declared defaults that an existing file lacks.
set(progressive_affixes_config "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-progressive-affixes.toml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${progressive_affixes_config}")
file(READ "${progressive_affixes_config}" PROGRESSIVE_AFFIXES_DEFAULT_CONFIG)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/default_config.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/default_config.hpp"
    @ONLY
)

add_library(ruffneckk_progressive_affixes SHARED
    src/plugin.cpp
    src/plugin.rc
)

target_include_directories(ruffneckk_progressive_affixes PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(ruffneckk_progressive_affixes PRIVATE RuffnecKk::CommonV060)
target_compile_features(ruffneckk_progressive_affixes PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(ruffneckk_progressive_affixes PRIVATE /EHsc)
endif()
set_target_properties(ruffneckk_progressive_affixes PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-progressive-affixes"
    PREFIX ""
)

if(BUILD_TESTING)
    add_executable(ruffneckk_progressive_affixes_tests
        tests/policy_tests.cpp
    )
    target_link_libraries(ruffneckk_progressive_affixes_tests PRIVATE RuffnecKk::Common)
    target_compile_features(ruffneckk_progressive_affixes_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(ruffneckk_progressive_affixes_tests PRIVATE /EHsc)
    endif()
    target_include_directories(ruffneckk_progressive_affixes_tests PRIVATE src)
    add_test(
        NAME ruffneckk.progressive-affixes.policy
        COMMAND ruffneckk_progressive_affixes_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-progressive-affixes.toml"
    )

    # The plugin itself against stand-in SDK services and the game's own bytes
    add_executable(ruffneckk_progressive_affixes_plugin_tests tests/plugin_tests.cpp)
    target_link_libraries(ruffneckk_progressive_affixes_plugin_tests PRIVATE RuffnecKk::CommonV060)
    target_compile_features(ruffneckk_progressive_affixes_plugin_tests PRIVATE cxx_std_20)
    target_compile_definitions(ruffneckk_progressive_affixes_plugin_tests PRIVATE NOMINMAX)
    target_include_directories(ruffneckk_progressive_affixes_plugin_tests PRIVATE
        src
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    if(MSVC)
        target_compile_options(ruffneckk_progressive_affixes_plugin_tests PRIVATE /EHsc)
    endif()
    add_test(
        NAME ruffneckk.progressive-affixes.plugin
        COMMAND ruffneckk_progressive_affixes_plugin_tests
    )
endif()
