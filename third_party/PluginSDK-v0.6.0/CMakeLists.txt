cmake_minimum_required(VERSION 3.28)

project(D2RLPluginSDKV060Vendor LANGUAGES CXX RC)

add_library(D2RLPluginV060 INTERFACE)
add_library(D2RLPluginV060::D2RLPluginV060 ALIAS D2RLPluginV060)

target_include_directories(D2RLPluginV060 INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_compile_features(D2RLPluginV060 INTERFACE cxx_std_20)
