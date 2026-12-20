if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(RuffnecKkInstantMercenaryAuras LANGUAGES CXX RC)
    include(CTest)
    add_subdirectory(../../third_party/PluginSDK-v5 "${CMAKE_BINARY_DIR}/_deps/PluginSDK-v5")
    add_subdirectory(../../common "${CMAKE_BINARY_DIR}/_deps/common")
endif()

add_library(ruffneckk_instant_mercenary_auras SHARED
    src/plugin.cpp
    src/plugin.rc
)

target_link_libraries(ruffneckk_instant_mercenary_auras PRIVATE
    RuffnecKk::CommonV5
    bcrypt
)
target_compile_features(ruffneckk_instant_mercenary_auras PRIVATE cxx_std_20)
set_target_properties(ruffneckk_instant_mercenary_auras PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-instant-mercenary-auras"
    PREFIX ""
)

if(BUILD_TESTING)
    # Activation policy runs without a game DLL. The admission test also maps the
    # Left Click Auras provider DLL; set INSTANT_AURAS_PROVIDER_DLL to include it.
    set(INSTANT_AURAS_PROVIDER_DLL "" CACHE FILEPATH "Left Click Auras provider DLL for the admission test")
    add_executable(ruffneckk_instant_mercenary_auras_tests tests/activation_tests.cpp)
    target_compile_features(ruffneckk_instant_mercenary_auras_tests PRIVATE cxx_std_20)
    target_compile_options(ruffneckk_instant_mercenary_auras_tests PRIVATE /UNDEBUG)
    target_link_libraries(ruffneckk_instant_mercenary_auras_tests PRIVATE RuffnecKk::CommonV5 bcrypt)
    if(INSTANT_AURAS_PROVIDER_DLL)
        target_compile_definitions(ruffneckk_instant_mercenary_auras_tests PRIVATE
            INSTANT_AURAS_PROVIDER_PATH=L"${INSTANT_AURAS_PROVIDER_DLL}")
    endif()
    add_test(
        NAME ruffneckk.instant-mercenary-auras.activation
        COMMAND ruffneckk_instant_mercenary_auras_tests
    )
endif()
