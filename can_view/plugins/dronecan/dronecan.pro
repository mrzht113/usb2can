# DroneCAN 协议插件：qmake 工程。作为 can_view.pro 的子目录构建时输出到顶层 build/plugins。
TEMPLATE = lib
CONFIG += plugin c++17
TARGET = dronecan
QT += core gui

INCLUDEPATH += $$PWD/../../sdk/include

DESTDIR = $$OUT_PWD/../../plugins
HEADERS += dronecanplugin.h
SOURCES += dronecanplugin.cpp
