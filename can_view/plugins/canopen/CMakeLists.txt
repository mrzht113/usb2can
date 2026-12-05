# CANopen 协议插件（独立 DLL）：解析器 + 维护页（NMT / SDO / 0x1F50 升级）
#
# 作为 can_view 的子目录构建时，父工程提供 QT_VERSION_MAJOR、CAN_VIEW_SDK_INCLUDE_DIR、
# CAN_VIEW_PLUGIN_OUTPUT_DIR；单独打开本目录构建时，下面的 if 分支自己找 Qt 和 SDK。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(canopen_plugin LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core Gui Widgets)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Gui Widgets)
    get_filename_component(CAN_VIEW_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/include" ABSOLUTE)
    set(CAN_VIEW_PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/plugins")
endif()

# SDO 客户端和升级流程和命令行工具 canopen_ota 共用（源码在顶层 src/canopen/）
set(CANOPEN_SHARED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src/canopen")

add_library(canopen_plugin MODULE
    canopenplugin.cpp canopenplugin.h
    canopenpage.cpp canopenpage.h
    "${CANOPEN_SHARED_DIR}/sdo_client.cpp" "${CANOPEN_SHARED_DIR}/sdo_client.h"
    "${CANOPEN_SHARED_DIR}/canopen_ota.cpp" "${CANOPEN_SHARED_DIR}/canopen_ota.h")
set_target_properties(canopen_plugin PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME canopen
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CAN_VIEW_PLUGIN_OUTPUT_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CAN_VIEW_PLUGIN_OUTPUT_DIR}")
target_include_directories(canopen_plugin PRIVATE
    "${CAN_VIEW_SDK_INCLUDE_DIR}"
    "${CANOPEN_SHARED_DIR}")
target_link_libraries(canopen_plugin PRIVATE
    Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Gui Qt${QT_VERSION_MAJOR}::Widgets)
