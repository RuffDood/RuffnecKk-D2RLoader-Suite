if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkCharmAuraTriggerFix LANGUAGES CXX RC)
    include(CTest)
    add_subdirectory(../../third_party/PluginSDK-v0.6.0 "${CMAKE_BINARY_DIR}/_deps/PluginSDK-v0.6.0")
    include(../../third_party/PluginSDK/cmake/D2RLPluginEmbedConfig.cmake)
else()
    enable_language(RC)
endif()

if(TARGET RuffnecKk::CommonV060)
    set(CHARM_AURA_LIBRARY RuffnecKk::CommonV060)
else()
    set(CHARM_AURA_LIBRARY D2RLPluginV060::D2RLPluginV060)
endif()

add_library(ruffneckk_charm_aura_trigger_fix SHARED
    src/plugin.cpp
    src/plugin.rc
)
target_link_libraries(ruffneckk_charm_aura_trigger_fix PRIVATE ${CHARM_AURA_LIBRARY})
target_compile_features(ruffneckk_charm_aura_trigger_fix PRIVATE cxx_std_20)
set_target_properties(ruffneckk_charm_aura_trigger_fix PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-charm-aura-trigger-fix"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)
d2rlplugin_embed_config(
    TARGET ruffneckk_charm_aura_trigger_fix
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-charm-aura-trigger-fix.toml"
)
if(MSVC)
    target_compile_options(ruffneckk_charm_aura_trigger_fix PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/W4 /EHsc>)
    target_link_options(ruffneckk_charm_aura_trigger_fix PRIVATE /Brepro)
endif()

if(BUILD_TESTING)
    add_executable(ruffneckk_charm_aura_trigger_fix_tests tests/plugin_tests.cpp)
    target_link_libraries(ruffneckk_charm_aura_trigger_fix_tests PRIVATE ${CHARM_AURA_LIBRARY})
    target_compile_features(ruffneckk_charm_aura_trigger_fix_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(ruffneckk_charm_aura_trigger_fix_tests PRIVATE /W4 /EHsc)
    endif()
    add_test(NAME ruffneckk.charm-aura-trigger-fix
        COMMAND ruffneckk_charm_aura_trigger_fix_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-charm-aura-trigger-fix.toml")
endif()
