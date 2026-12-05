# 插件模板：复制本目录到 can_view/plugins/ 下改名，然后
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=<Qt 目录>
#   cmake --build build
# 生成的 DLL 在 build/plugins/ 下，拷到 can_view.exe 旁边的 plugins/ 即可。
cmake_minimum_required(VERSION 3.16)
project(example_plugin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core Gui)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Gui)

# SDK 头文件目录（相对本模板位置；单独拷走后改成 SDK 的实际路径）
get_filename_component(CAN_VIEW_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../include" ABSOLUTE)

add_library(example_plugin MODULE myplugin.cpp myplugin.h)
set_target_properties(example_plugin PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME example          # 生成 example.dll
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins")
target_include_directories(example_plugin PRIVATE "${CAN_VIEW_SDK_INCLUDE_DIR}")
target_link_libraries(example_plugin PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Gui)
