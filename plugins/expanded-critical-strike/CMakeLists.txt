enable_language(RC)

include(FetchContent)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(tomlplusplus)

set(EXPANDED_CRITICAL_STRIKE_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-expanded-critical-strike.toml")

function(expanded_critical_strike_options target)
    target_link_libraries(${target} PRIVATE RuffnecKk::CommonV060 tomlplusplus::tomlplusplus)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive- /utf-8 /EHsc>)
    endif()
endfunction()

add_library(ruffneckk_expanded_critical_strike SHARED src/plugin.cpp src/rules.cpp src/mastery.cpp src/plugin.rc)
expanded_critical_strike_options(ruffneckk_expanded_critical_strike)
set_target_properties(ruffneckk_expanded_critical_strike PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-expanded-critical-strike"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)
d2rlplugin_embed_config(TARGET ruffneckk_expanded_critical_strike FILE "${EXPANDED_CRITICAL_STRIKE_CONFIG}")

if(BUILD_TESTING)
    add_executable(ruffneckk_expanded_critical_strike_tests tests/rules_tests.cpp src/rules.cpp src/mastery.cpp)
    expanded_critical_strike_options(ruffneckk_expanded_critical_strike_tests)
    add_test(NAME ruffneckk.expanded-critical-strike
        COMMAND ruffneckk_expanded_critical_strike_tests "${EXPANDED_CRITICAL_STRIKE_CONFIG}")
endif()
