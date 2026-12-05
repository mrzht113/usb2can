# CANopen 协议插件：qmake 工程。作为 can_view.pro 的子目录构建时输出到顶层 build/plugins。
TEMPLATE = lib
CONFIG += plugin c++17
TARGET = canopen
QT += core gui widgets

INCLUDEPATH += $$PWD/../../sdk/include $$PWD/../../src/canopen

DESTDIR = $$OUT_PWD/../../plugins
HEADERS += canopenplugin.h canopenpage.h \
    $$PWD/../../src/canopen/sdo_client.h $$PWD/../../src/canopen/canopen_ota.h
SOURCES += canopenplugin.cpp canopenpage.cpp \
    $$PWD/../../src/canopen/sdo_client.cpp $$PWD/../../src/canopen/canopen_ota.cpp
