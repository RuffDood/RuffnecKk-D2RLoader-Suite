# Builds alone with -DD2RL_SDK_DIR=<PluginSDK v0.6.0>, or as a RuffnecKk Suite plugin directory.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkTerrorZoneChests LANGUAGES CXX RC)
    include(CTest)
    if(NOT EXISTS "${D2RL_SDK_DIR}/include/D2RLPlugin/api.h")
        message(FATAL_ERROR "Set D2RL_SDK_DIR to a D2RLoader PluginSDK v0.6.0 checkout.")
    endif()
    # The Suite provides this target itself.
    add_library(RuffnecKkSuiteCommonV060 INTERFACE)
    add_library(RuffnecKk::CommonV060 ALIAS RuffnecKkSuiteCommonV060)
    target_include_directories(RuffnecKkSuiteCommonV060 INTERFACE "${D2RL_SDK_DIR}/include")
else()
    enable_language(RC)
endif()

function(terror_zone_chests_options target)
    target_link_libraries(${target} PRIVATE RuffnecKk::CommonV060)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive- /utf-8 /EHsc>)
    endif()
endfunction()

add_library(ruffneckk_terror_zone_chests SHARED src/plugin.cpp src/plugin.rc)
terror_zone_chests_options(ruffneckk_terror_zone_chests)
set_target_properties(ruffneckk_terror_zone_chests PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-terror-zone-chests"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)

if(BUILD_TESTING)
    add_executable(ruffneckk_terror_zone_chests_tests tests/plugin_tests.cpp)
    terror_zone_chests_options(ruffneckk_terror_zone_chests_tests)
    add_test(NAME ruffneckk.terror-zone-chests COMMAND ruffneckk_terror_zone_chests_tests)
endif()
