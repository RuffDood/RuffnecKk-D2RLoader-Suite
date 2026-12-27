if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkItemDurability LANGUAGES CXX RC)
    include(CTest)
    add_subdirectory(../../third_party/PluginSDK-v0.6.0 "${CMAKE_BINARY_DIR}/_deps/PluginSDK-v0.6.0")
    include(../../third_party/PluginSDK/cmake/D2RLPluginEmbedConfig.cmake)
else()
    enable_language(RC)
endif()

if(TARGET RuffnecKk::CommonV060)
    set(ITEM_DURABILITY_LIBRARY RuffnecKk::CommonV060)
else()
    set(ITEM_DURABILITY_LIBRARY D2RLPluginV060::D2RLPluginV060)
endif()
set(ITEM_DURABILITY_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-item-durability.toml")

add_library(ruffneckk_item_durability SHARED
    src/plugin.cpp
    src/plugin.rc
)
target_link_libraries(ruffneckk_item_durability PRIVATE ${ITEM_DURABILITY_LIBRARY})
target_compile_features(ruffneckk_item_durability PRIVATE cxx_std_20)
set_target_properties(ruffneckk_item_durability PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-item-durability"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)
d2rlplugin_embed_config(TARGET ruffneckk_item_durability FILE "${ITEM_DURABILITY_CONFIG}")
if(MSVC)
    target_compile_options(ruffneckk_item_durability PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/W4 /EHsc>)
    target_link_options(ruffneckk_item_durability PRIVATE /Brepro)
endif()

if(BUILD_TESTING)
    foreach(test_name policy plugin)
        set(test_target ruffneckk_item_durability_${test_name}_tests)
        add_executable(${test_target} tests/${test_name}_tests.cpp)
        target_link_libraries(${test_target} PRIVATE ${ITEM_DURABILITY_LIBRARY})
        target_compile_features(${test_target} PRIVATE cxx_std_20)
        target_include_directories(${test_target} PRIVATE src)
        if(MSVC)
            target_compile_options(${test_target} PRIVATE /W4 /EHsc)
        endif()
        add_test(NAME ruffneckk.item-durability.${test_name}
            COMMAND ${test_target} "${ITEM_DURABILITY_CONFIG}")
    endforeach()
endif()
