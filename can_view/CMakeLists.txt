cmake_minimum_required(VERSION 3.16)
project(can_view VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# 源码按功能分目录：app 主窗口、device 设备与传输、plugin 协议插件装载、decode 解码配置、
# view 帧表格与视图、send 发送、bus RS485/EtherCAT 配置、dialogs 其它对话框、record 录制与回放（SQLite）。
# #include 只写文件名，靠这些 include 路径找到。sdk/include 是对外发布的插件 SDK。
set(CAN_VIEW_SRC_DIRS src/app src/device src/plugin src/decode src/view src/send src/bus src/dialogs src/record src/canopen sdk/include)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network Sql)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network Sql)
find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS SerialPort)

if(MSVC)
    add_compile_options(/utf-8)
endif()

set(SOURCES
    src/app/main.cpp
    sdk/include/canframe.h
    sdk/include/canplugin.h
    sdk/include/canpluginutil.h
    sdk/include/canviewhost.h
    src/device/candevice.h
    src/device/virtualdevice.h
    src/device/virtualdevice.cpp
    src/view/frametablemodel.h
    src/view/frametablemodel.cpp
    src/view/framefilterproxy.h
    src/view/framefilterproxy.cpp
    src/dialogs/devicemanagerdialog.h
    src/dialogs/devicemanagerdialog.cpp
    src/send/sendwidget.h
    src/view/channelselector.h
    src/view/canviewpage.h
    src/send/periodicsendwidget.h
    src/view/channelselector.cpp
    src/view/canviewpage.cpp
    src/send/periodicsendwidget.cpp
    src/decode/cyphal.h
    src/decode/cyphal.cpp
    src/send/cyphalpublishwidget.h
    src/send/cyphalpublishwidget.cpp
    src/send/sendwidget.cpp
    src/view/seriallogwidget.h
    src/view/seriallogwidget.cpp
    src/plugin/pluginmanager.h
    src/plugin/pluginmanager.cpp
    src/plugin/pluginpage.h
    src/plugin/pluginpage.cpp
    src/decode/protocolconfig.h
    src/decode/protocolconfig.cpp
    src/dialogs/protocolconfigdialog.h
    src/dialogs/protocolconfigdialog.cpp
    src/view/framedelegate.h
    src/view/framedelegate.cpp
    src/app/mainwindow.h
    src/app/mainwindow.cpp
    src/bus/busconfig.h
    src/bus/busconfig.cpp
    src/bus/busconfigdialog.h
    src/bus/busconfigdialog.cpp
    src/bus/rs485configwidget.h
    src/bus/rs485configwidget.cpp
    src/bus/ethercatconfigwidget.h
    src/bus/ethercatconfigwidget.cpp
    src/record/recordfile.h
    src/record/recordfile.cpp
    src/record/framerecorder.h
    src/record/framerecorder.cpp
    src/record/frameplayer.h
    src/record/frameplayer.cpp
    src/record/recordwidget.h
    src/record/recordwidget.cpp
)

add_executable(can_view WIN32 ${SOURCES})
# U2C 协议定义与 STM32 固件共用
set(U2C_PROTOCOL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../protocol CACHE PATH "Directory containing u2c_proto.h")
target_include_directories(can_view PRIVATE ${CAN_VIEW_SRC_DIRS} ${U2C_PROTOCOL_DIR})
target_link_libraries(can_view PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Sql)

# ---- 协议插件 --------------------------------------------------------------
# 主程序只做报文显示，协议解析由插件提供：每个插件编译成独立 DLL，输出到 build/plugins/，
# 启动时由 PluginManager 从 can_view.exe 旁的 plugins/ 目录加载。第三方插件按 sdk/ 开发。
set(CAN_VIEW_SDK_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/sdk/include)
set(CAN_VIEW_PLUGIN_OUTPUT_DIR ${CMAKE_BINARY_DIR}/plugins)
add_subdirectory(plugins/canopen)
add_subdirectory(plugins/cyphal)
add_subdirectory(plugins/dronecan)
add_subdirectory(plugins/j1939)

# 插件自测（不需要界面）：plugin_test [插件目录]
add_executable(plugin_test tests/plugin_test.cpp
    src/plugin/pluginmanager.h src/plugin/pluginmanager.cpp
    src/decode/protocolconfig.h src/decode/protocolconfig.cpp)
target_include_directories(plugin_test PRIVATE ${CAN_VIEW_SRC_DIRS})
target_link_libraries(plugin_test PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Gui)

# CANopen 维护工具：NMT 静默 + CiA 302-3 SDO 升级（0x1F50/0x1F51）
add_executable(canopen_ota tests/canopen_ota.cpp
    src/device/candevice.h
    src/canopen/sdo_client.h src/canopen/sdo_client.cpp
    src/canopen/canopen_ota.h src/canopen/canopen_ota.cpp)
target_include_directories(canopen_ota PRIVATE ${CAN_VIEW_SRC_DIRS} ${U2C_PROTOCOL_DIR})
target_link_libraries(canopen_ota PRIVATE Qt${QT_VERSION_MAJOR}::Core)
if(WIN32)
    target_sources(canopen_ota PRIVATE
        src/device/winusblink.h src/device/winusblink.cpp
        src/device/u2c2device.h src/device/u2c2device.cpp
        src/device/u2c2command.h src/device/u2c2command.cpp)
    target_link_libraries(canopen_ota PRIVATE winusb setupapi)
    target_compile_definitions(canopen_ota PRIVATE HAVE_WINUSB)
endif()
if(Qt${QT_VERSION_MAJOR}SerialPort_FOUND)
    target_sources(canopen_ota PRIVATE
        src/device/slcandevice.h src/device/slcandevice.cpp
        src/device/bytetransport.h src/device/serialtransport.h src/device/serialtransport.cpp)
    target_link_libraries(canopen_ota PRIVATE Qt${QT_VERSION_MAJOR}::SerialPort)
    target_compile_definitions(canopen_ota PRIVATE HAVE_SERIALPORT)
endif()

# 录制 / 回放自测（不需要硬件）：rec_test [临时目录]
add_executable(rec_test tests/rec_test.cpp
    sdk/include/canframe.h
    src/record/recordfile.h src/record/recordfile.cpp
    src/record/framerecorder.h src/record/framerecorder.cpp
    src/record/frameplayer.h src/record/frameplayer.cpp)
target_include_directories(rec_test PRIVATE ${CAN_VIEW_SRC_DIRS})
target_link_libraries(rec_test PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Sql)

if(Qt${QT_VERSION_MAJOR}SerialPort_FOUND)
    target_sources(can_view PRIVATE
        src/device/slcandevice.h src/device/slcandevice.cpp
        src/device/bytetransport.h src/device/serialtransport.h src/device/serialtransport.cpp
        src/device/u2cdevice.h src/device/u2cdevice.cpp)
    target_link_libraries(can_view PRIVATE Qt${QT_VERSION_MAJOR}::SerialPort)
    target_compile_definitions(can_view PRIVATE HAVE_SERIALPORT)
    message(STATUS "Qt SerialPort found: USB2CAN (SLCAN) device enabled")
else()
    message(STATUS "Qt SerialPort not found: only virtual device available")
endif()

# U2C v2：WinUSB 批量端点（Windows）
if(WIN32)
    target_sources(can_view PRIVATE src/device/winusblink.h src/device/winusblink.cpp src/device/u2c2device.h src/device/u2c2device.cpp
        src/device/u2c2command.h src/device/u2c2command.cpp src/device/otaclient.h src/device/otaclient.cpp src/dialogs/otadialog.h src/dialogs/otadialog.cpp)
    target_link_libraries(can_view PRIVATE winusb setupapi)
    target_compile_definitions(can_view PRIVATE HAVE_WINUSB)
endif()

# U2C 硬件联调程序：u2c_hwtest <U2C串口> <SLCAN串口>
if(Qt${QT_VERSION_MAJOR}SerialPort_FOUND)
    add_executable(u2c_hwtest
        tests/u2c_hwtest.cpp
        src/device/candevice.h sdk/include/canframe.h
        src/device/slcandevice.h src/device/slcandevice.cpp
        src/device/bytetransport.h src/device/serialtransport.h src/device/serialtransport.cpp
        src/device/u2cdevice.h src/device/u2cdevice.cpp)
    target_include_directories(u2c_hwtest PRIVATE ${CAN_VIEW_SRC_DIRS} ${U2C_PROTOCOL_DIR})
    target_link_libraries(u2c_hwtest PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::SerialPort)
    if(WIN32)
        target_sources(u2c_hwtest PRIVATE src/device/winusblink.h src/device/winusblink.cpp src/device/u2c2device.h src/device/u2c2device.cpp
            src/device/u2c2command.h src/device/u2c2command.cpp)
        target_link_libraries(u2c_hwtest PRIVATE winusb setupapi)
        target_compile_definitions(u2c_hwtest PRIVATE HAVE_WINUSB)
    endif()
endif()

# U2C v2 固件升级命令行工具：u2c_ota info | flash app.bin | ...
if(WIN32)
    add_executable(u2c_ota tests/u2c_ota.cpp
        src/device/winusblink.h src/device/winusblink.cpp src/device/u2c2command.h src/device/u2c2command.cpp src/device/otaclient.h src/device/otaclient.cpp)
    target_include_directories(u2c_ota PRIVATE ${CAN_VIEW_SRC_DIRS} ${U2C_PROTOCOL_DIR})
    target_link_libraries(u2c_ota PRIVATE Qt${QT_VERSION_MAJOR}::Core winusb setupapi)

    # 抓包 + Cyphal 解码：u2c_dump [秒] [波特率] [send <ID> <数据>]...
    add_executable(u2c_dump tests/u2c_dump.cpp
        src/device/candevice.h sdk/include/canframe.h src/device/winusblink.h src/device/winusblink.cpp
        src/device/u2c2device.h src/device/u2c2device.cpp src/device/u2c2command.h src/device/u2c2command.cpp)
    target_include_directories(u2c_dump PRIVATE ${CAN_VIEW_SRC_DIRS} ${U2C_PROTOCOL_DIR})
    target_link_libraries(u2c_dump PRIVATE Qt${QT_VERSION_MAJOR}::Core winusb setupapi)
    target_compile_definitions(u2c_dump PRIVATE HAVE_WINUSB)
endif()
