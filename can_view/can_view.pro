# CAN View 主程序 + 协议插件（qmake 工程）。
# 直接用 Qt Creator 打开本文件即可：会先编译 app，再编译 plugins/ 下的协议插件。
# 输出：can_view.exe 在构建目录顶层，插件 DLL 在构建目录的 plugins/ 下。
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = app canopen cyphal dronecan j1939

app.file = app/can_view.pro
canopen.file = plugins/canopen/canopen.pro
cyphal.file = plugins/cyphal/cyphal.pro
dronecan.file = plugins/dronecan/dronecan.pro
j1939.file = plugins/j1939/j1939.pro
