cmake_minimum_required(VERSION 3.28)

project(D2RLPluginSDKV5Vendor LANGUAGES CXX RC)

add_library(D2RLPluginV5 INTERFACE)
add_library(D2RLPluginV5::D2RLPluginV5 ALIAS D2RLPluginV5)

target_include_directories(D2RLPluginV5 INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_compile_features(D2RLPluginV5 INTERFACE cxx_std_20)
