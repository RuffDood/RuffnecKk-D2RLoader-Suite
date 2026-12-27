enable_language(RC)

include(FetchContent)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(tomlplusplus)

set(BULK_CURRENCY_DEPOSIT_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/config/bulk-currency-deposit.toml")
set(BULK_CURRENCY_DEPOSIT_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/assets")

function(bulk_currency_deposit_options target)
    target_link_libraries(${target} PRIVATE RuffnecKk::CommonV060 tomlplusplus::tomlplusplus)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive- /utf-8 /EHsc>)
    endif()
endfunction()

add_library(ruffneckk_bulk_currency_deposit SHARED src/plugin.cpp src/plugin.rc)
bulk_currency_deposit_options(ruffneckk_bulk_currency_deposit)
file(GLOB BULK_CURRENCY_DEPOSIT_SPRITES CONFIGURE_DEPENDS "${BULK_CURRENCY_DEPOSIT_ASSETS}/*.sprite")
set_property(SOURCE src/plugin.rc APPEND PROPERTY OBJECT_DEPENDS "${BULK_CURRENCY_DEPOSIT_SPRITES}")
set_target_properties(ruffneckk_bulk_currency_deposit PROPERTIES
    OUTPUT_NAME "d2rl-ruffneckk-bulk-currency-deposit"
    PREFIX ""
    RUFFNECKK_PUBLIC_ARCHIVE_ELIGIBLE TRUE
)
d2rlplugin_embed_config(TARGET ruffneckk_bulk_currency_deposit FILE "${BULK_CURRENCY_DEPOSIT_CONFIG}")

if(BUILD_TESTING)
    foreach(test_name policy deposit)
        set(test_target ruffneckk_bulk_currency_deposit_${test_name}_tests)
        add_executable(${test_target} tests/${test_name}_tests.cpp)
        bulk_currency_deposit_options(${test_target})
        target_include_directories(${test_target} PRIVATE src)
        target_compile_definitions(${test_target} PRIVATE
            BULK_CURRENCY_DEPOSIT_CONFIG_FILE="${BULK_CURRENCY_DEPOSIT_CONFIG}"
            BULK_CURRENCY_DEPOSIT_BUTTON_MOLD_FILE="${BULK_CURRENCY_DEPOSIT_ASSETS}/button-mold.sprite"
            BULK_CURRENCY_DEPOSIT_BUTTON_MOLD_LOWEND_FILE="${BULK_CURRENCY_DEPOSIT_ASSETS}/button-mold.lowend.sprite"
            BULK_CURRENCY_DEPOSIT_BUTTON_FILE="${BULK_CURRENCY_DEPOSIT_ASSETS}/deposit-button.sprite"
            BULK_CURRENCY_DEPOSIT_BUTTON_LOWEND_FILE="${BULK_CURRENCY_DEPOSIT_ASSETS}/deposit-button.lowend.sprite")
        add_test(NAME ruffneckk.bulk-currency-deposit.${test_name} COMMAND ${test_target})
    endforeach()
endif()
