enable_language(RC)

include(FetchContent)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(tomlplusplus)

set(BULK_SKILL_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/config/BulkSkillPointAllocation.toml")

add_library(ruffneckk_bulk_skill_point_allocation SHARED
    src/plugin.cpp
    src/plugin.rc
)
set_property(SOURCE src/plugin.rc APPEND PROPERTY OBJECT_DEPENDS "${BULK_SKILL_CONFIG}")
target_link_libraries(ruffneckk_bulk_skill_point_allocation
    PRIVATE RuffnecKk::CommonV060 tomlplusplus::tomlplusplus user32)
target_compile_features(ruffneckk_bulk_skill_point_allocation PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(ruffneckk_bulk_skill_point_allocation PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/EHsc> $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()
set_target_properties(ruffneckk_bulk_skill_point_allocation PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-bulk-skill-point-allocation"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)

if(BUILD_TESTING)
    add_executable(ruffneckk_bulk_skill_point_allocation_rules_tests tests/rules_tests.cpp)
    add_executable(ruffneckk_bulk_skill_point_allocation_settings_tests tests/settings_callback_tests.cpp)
    foreach(test_target ruffneckk_bulk_skill_point_allocation_rules_tests ruffneckk_bulk_skill_point_allocation_settings_tests)
        target_link_libraries(${test_target} PRIVATE RuffnecKk::CommonV060 tomlplusplus::tomlplusplus)
        target_compile_features(${test_target} PRIVATE cxx_std_20)
        target_include_directories(${test_target} PRIVATE src)
        if(MSVC)
            target_compile_options(${test_target} PRIVATE /EHsc /utf-8)
        endif()
    endforeach()
    add_dependencies(ruffneckk_bulk_skill_point_allocation_settings_tests ruffneckk_bulk_skill_point_allocation)
    add_test(
        NAME ruffneckk.bulk-skill-point-allocation.rules
        COMMAND ruffneckk_bulk_skill_point_allocation_rules_tests
            "${BULK_SKILL_CONFIG}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/1.5.0.toml"
    )
    add_test(
        NAME ruffneckk.bulk-skill-point-allocation.settings-callbacks
        COMMAND ruffneckk_bulk_skill_point_allocation_settings_tests
            "$<TARGET_FILE:ruffneckk_bulk_skill_point_allocation>"
    )
endif()
