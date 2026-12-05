# 插件模板的 qmake 工程（可选，和 CMakeLists.txt 二选一）
TEMPLATE = lib
CONFIG += plugin c++17
TARGET = example
QT += core gui

# SDK 头文件目录（相对本模板位置；单独拷走后改成 SDK 的实际路径）
INCLUDEPATH += $$PWD/../include

DESTDIR = $$OUT_PWD/plugins
HEADERS += myplugin.h
SOURCES += myplugin.cpp
