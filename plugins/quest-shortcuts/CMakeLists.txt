enable_language(RC)

include(FetchContent)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(tomlplusplus)

function(quest_shortcuts_options target)
    target_include_directories(${target} PRIVATE src third_party/d2rai-toolkit)
    target_link_libraries(${target} PRIVATE RuffnecKk::CommonV060 tomlplusplus::tomlplusplus)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive- /utf-8 /EHsc>)
    endif()
endfunction()

add_library(ruffneckk_quest_shortcuts SHARED
    src/plugin.cpp src/game.cpp src/golden_bird.cpp src/meshif.cpp src/hellforge.cpp src/anya.cpp src/text.cpp src/plugin.rc
    third_party/d2rai-toolkit/sig.cpp)
quest_shortcuts_options(ruffneckk_quest_shortcuts)
set_target_properties(ruffneckk_quest_shortcuts PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-quest-shortcuts"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)

if(BUILD_TESTING)
    add_executable(ruffneckk_quest_shortcuts_tests tests/tests.cpp)
    quest_shortcuts_options(ruffneckk_quest_shortcuts_tests)
    add_test(NAME ruffneckk.quest-shortcuts COMMAND ruffneckk_quest_shortcuts_tests)
endif()
