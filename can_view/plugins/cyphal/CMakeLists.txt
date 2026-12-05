# Cyphal/CAN 协议插件（独立 DLL）
#
# 作为 can_view 的子目录构建时，父工程提供 QT_VERSION_MAJOR、CAN_VIEW_SDK_INCLUDE_DIR、
# CAN_VIEW_PLUGIN_OUTPUT_DIR；单独打开本目录构建时，下面的 if 分支自己找 Qt 和 SDK。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(cyphal_plugin LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core Gui)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Gui)
    get_filename_component(CAN_VIEW_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/include" ABSOLUTE)
    set(CAN_VIEW_PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/plugins")
endif()

add_library(cyphal_plugin MODULE cyphalplugin.cpp cyphalplugin.h)
set_target_properties(cyphal_plugin PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME cyphal
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CAN_VIEW_PLUGIN_OUTPUT_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CAN_VIEW_PLUGIN_OUTPUT_DIR}")
target_include_directories(cyphal_plugin PRIVATE "${CAN_VIEW_SDK_INCLUDE_DIR}")
target_link_libraries(cyphal_plugin PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Gui)
