enable_language(RC)

set(MASS_IDENTIFY_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/config/ruffneckk-mass-identify.toml")

function(mass_identify_options target)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive- /utf-8 /EHsc>)
    endif()
endfunction()

add_library(ruffneckk_mass_identify SHARED src/plugin.cpp src/plugin.rc)
target_link_libraries(ruffneckk_mass_identify PRIVATE RuffnecKk::CommonV060)
mass_identify_options(ruffneckk_mass_identify)
set_target_properties(ruffneckk_mass_identify PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-mass-identify"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)
d2rlplugin_embed_config(TARGET ruffneckk_mass_identify FILE "${MASS_IDENTIFY_CONFIG}")

if(BUILD_TESTING)
    add_executable(ruffneckk_mass_identify_tests tests/policy_tests.cpp)
    target_include_directories(ruffneckk_mass_identify_tests PRIVATE src)
    mass_identify_options(ruffneckk_mass_identify_tests)
    add_test(NAME ruffneckk.mass-identify.policy COMMAND ruffneckk_mass_identify_tests "${MASS_IDENTIFY_CONFIG}")
endif()
