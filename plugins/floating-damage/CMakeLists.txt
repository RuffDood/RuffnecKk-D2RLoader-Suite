if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkFloatingDamage LANGUAGES CXX RC)
    include(CTest)
    option(
        RUFFNECKK_SUITE_WARNINGS_AS_ERRORS
        "Treat warnings from RuffnecKk Suite targets as errors"
        OFF
    )
    add_subdirectory(../../third_party/PluginSDK "${CMAKE_BINARY_DIR}/_deps/PluginSDK")
    add_subdirectory(../../third_party/PluginSDK-v0.6.0 "${CMAKE_BINARY_DIR}/_deps/PluginSDK-v0.6.0")
    add_subdirectory(../../common "${CMAKE_BINARY_DIR}/_deps/common")
else()
    enable_language(RC)
endif()

set(FLOATING_DAMAGE_CONFIG
    "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-floating-damage.toml"
)
file(READ "${FLOATING_DAMAGE_CONFIG}" FLOATING_DAMAGE_DEFAULT_TOML)
set(FLOATING_DAMAGE_GENERATED_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
file(MAKE_DIRECTORY "${FLOATING_DAMAGE_GENERATED_DIR}")
configure_file(
    src/default_config.hpp.in
    "${FLOATING_DAMAGE_GENERATED_DIR}/default_config.hpp"
    @ONLY
)

add_library(ruffneckk_floating_damage SHARED
    src/config_parser.cpp
    src/floating_damage.cpp
    src/guest_channel.cpp
    src/plugin.cpp
    src/text_painter.cpp
    src/plugin.rc
)
target_link_libraries(ruffneckk_floating_damage PRIVATE
    RuffnecKk::CommonV060
)
target_compile_features(ruffneckk_floating_damage PRIVATE cxx_std_20)
target_include_directories(ruffneckk_floating_damage PRIVATE
    src
    "${FLOATING_DAMAGE_GENERATED_DIR}"
)
if(MSVC)
    target_compile_options(ruffneckk_floating_damage PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
endif()
set_target_properties(ruffneckk_floating_damage PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-floating-damage"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)

d2rlplugin_embed_config(
    TARGET ruffneckk_floating_damage
    FILE "${FLOATING_DAMAGE_CONFIG}"
)

if(BUILD_TESTING)
    add_executable(ruffneckk_floating_damage_tests
        tests/config_tests.cpp
        src/config_parser.cpp
    )
    target_link_libraries(ruffneckk_floating_damage_tests PRIVATE
        RuffnecKk::CommonV060
    )
    target_compile_features(ruffneckk_floating_damage_tests PRIVATE cxx_std_20)
    target_include_directories(ruffneckk_floating_damage_tests PRIVATE
        src
        "${FLOATING_DAMAGE_GENERATED_DIR}"
    )
    if(MSVC)
        target_compile_options(ruffneckk_floating_damage_tests PRIVATE /EHsc)
    endif()
    add_test(
        NAME ruffneckk.floating-damage.config
        COMMAND ruffneckk_floating_damage_tests "${FLOATING_DAMAGE_CONFIG}"
    )

    add_executable(ruffneckk_floating_damage_hp_loss_tests
        tests/hp_loss_tests.cpp
    )
    target_link_libraries(ruffneckk_floating_damage_hp_loss_tests PRIVATE
        RuffnecKk::CommonV060
    )
    target_compile_features(
        ruffneckk_floating_damage_hp_loss_tests PRIVATE cxx_std_20)
    target_include_directories(
        ruffneckk_floating_damage_hp_loss_tests PRIVATE src)
    add_test(
        NAME ruffneckk.floating-damage.hp-loss
        COMMAND ruffneckk_floating_damage_hp_loss_tests
    )

    add_executable(ruffneckk_floating_damage_text_painter_tests
        tests/text_painter_tests.cpp
        src/text_painter.cpp
    )
    target_link_libraries(ruffneckk_floating_damage_text_painter_tests PRIVATE
        RuffnecKk::CommonV060
    )
    target_compile_features(
        ruffneckk_floating_damage_text_painter_tests PRIVATE cxx_std_20)
    target_include_directories(
        ruffneckk_floating_damage_text_painter_tests PRIVATE src)
    add_test(
        NAME ruffneckk.floating-damage.text-painter
        COMMAND ruffneckk_floating_damage_text_painter_tests
    )

    add_executable(ruffneckk_floating_damage_target_points_tests
        tests/target_points_tests.cpp
    )
    target_link_libraries(ruffneckk_floating_damage_target_points_tests PRIVATE
        RuffnecKk::CommonV060
    )
    target_compile_features(
        ruffneckk_floating_damage_target_points_tests PRIVATE cxx_std_20)
    target_include_directories(
        ruffneckk_floating_damage_target_points_tests PRIVATE src)
    add_test(
        NAME ruffneckk.floating-damage.target-points
        COMMAND ruffneckk_floating_damage_target_points_tests
    )

    add_executable(ruffneckk_floating_damage_guest_numbers_tests
        tests/guest_numbers_tests.cpp
    )
    target_link_libraries(ruffneckk_floating_damage_guest_numbers_tests PRIVATE
        RuffnecKk::CommonV060
    )
    target_compile_features(
        ruffneckk_floating_damage_guest_numbers_tests PRIVATE cxx_std_20)
    target_include_directories(
        ruffneckk_floating_damage_guest_numbers_tests PRIVATE src)
    add_test(
        NAME ruffneckk.floating-damage.guest-numbers
        COMMAND ruffneckk_floating_damage_guest_numbers_tests
    )

    add_executable(ruffneckk_floating_damage_running_total_tests
        tests/running_total_tests.cpp
    )
    target_link_libraries(ruffneckk_floating_damage_running_total_tests PRIVATE
        RuffnecKk::CommonV060
    )
    target_compile_features(
        ruffneckk_floating_damage_running_total_tests PRIVATE cxx_std_20)
    target_include_directories(
        ruffneckk_floating_damage_running_total_tests PRIVATE src)
    add_test(
        NAME ruffneckk.floating-damage.running-total
        COMMAND ruffneckk_floating_damage_running_total_tests
    )

    if(MSVC)
        get_filename_component(FLOATING_DAMAGE_MSVC_BIN_DIR
            "${CMAKE_LINKER}" DIRECTORY
        )
        find_program(FLOATING_DAMAGE_DUMPBIN_EXECUTABLE
            NAMES dumpbin
            HINTS "${FLOATING_DAMAGE_MSVC_BIN_DIR}"
            REQUIRED
        )
        find_program(FLOATING_DAMAGE_POWERSHELL_EXECUTABLE
            NAMES pwsh powershell
            REQUIRED
        )
        add_test(
            NAME ruffneckk.floating-damage.binary-policy
            COMMAND
                "${FLOATING_DAMAGE_POWERSHELL_EXECUTABLE}"
                -NoProfile
                -ExecutionPolicy Bypass
                -File
                    "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/Test-Suite.ps1"
                -FloatingDamageDll "$<TARGET_FILE:ruffneckk_floating_damage>"
                -DumpbinPath "${FLOATING_DAMAGE_DUMPBIN_EXECUTABLE}"
        )
        add_test(
            NAME ruffneckk.floating-damage.source-policy
            COMMAND
                "${FLOATING_DAMAGE_POWERSHELL_EXECUTABLE}"
                -NoProfile
                -ExecutionPolicy Bypass
                -File
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/Test-FloatingDamageSourcePolicy.ps1"
                -PluginDirectory "${CMAKE_CURRENT_SOURCE_DIR}"
        )
    endif()
endif()
