# CAN View 主程序：只做报文显示。协议解析在 plugins/ 下，运行时从 exe 旁的 plugins/ 加载。
QT += core gui widgets network sql
CONFIG += c++17
TARGET = can_view
TEMPLATE = app

msvc: QMAKE_CXXFLAGS += /utf-8

SRC = $$PWD/../src
SDK = $$PWD/../sdk/include

# 源码按功能分目录，#include 只写文件名；sdk/include 是对外的插件接口
INCLUDEPATH += $$PWD \
    $$SDK \
    $$SRC/app $$SRC/device $$SRC/plugin $$SRC/decode $$SRC/view $$SRC/send \
    $$SRC/bus $$SRC/dialogs $$SRC/record $$PWD/../../protocol

# 和插件同一层：shadow 构建时 exe 在 build/，插件在 build/plugins/
DESTDIR = $$OUT_PWD/..

HEADERS += \
    $$SRC/app/mainwindow.h \
    $$SRC/device/candevice.h \
    $$SRC/device/virtualdevice.h \
    $$SRC/plugin/pluginmanager.h \
    $$SRC/plugin/pluginpage.h \
    $$SRC/decode/protocolconfig.h \
    $$SRC/dialogs/protocolconfigdialog.h \
    $$SRC/dialogs/devicemanagerdialog.h \
    $$SRC/view/frametablemodel.h \
    $$SRC/view/framefilterproxy.h \
    $$SRC/view/framedelegate.h \
    $$SRC/view/canviewpage.h \
    $$SRC/view/channelselector.h \
    $$SRC/view/seriallogwidget.h \
    $$SRC/send/sendwidget.h \
    $$SRC/send/periodicsendwidget.h \
    $$SRC/send/cyphalpublishwidget.h \
    $$SRC/decode/cyphal.h \
    $$SRC/bus/busconfig.h \
    $$SRC/bus/busconfigdialog.h \
    $$SRC/bus/rs485configwidget.h \
    $$SRC/bus/ethercatconfigwidget.h \
    $$SRC/record/recordfile.h \
    $$SRC/record/framerecorder.h \
    $$SRC/record/frameplayer.h \
    $$SRC/record/recordwidget.h \
    $$SDK/canframe.h \
    $$SDK/canplugin.h \
    $$SDK/canpluginutil.h

SOURCES += \
    $$SRC/app/main.cpp \
    $$SRC/app/mainwindow.cpp \
    $$SRC/device/virtualdevice.cpp \
    $$SRC/plugin/pluginmanager.cpp \
    $$SRC/plugin/pluginpage.cpp \
    $$SRC/decode/protocolconfig.cpp \
    $$SRC/dialogs/protocolconfigdialog.cpp \
    $$SRC/dialogs/devicemanagerdialog.cpp \
    $$SRC/view/frametablemodel.cpp \
    $$SRC/view/framefilterproxy.cpp \
    $$SRC/view/framedelegate.cpp \
    $$SRC/view/canviewpage.cpp \
    $$SRC/view/channelselector.cpp \
    $$SRC/view/seriallogwidget.cpp \
    $$SRC/send/sendwidget.cpp \
    $$SRC/send/periodicsendwidget.cpp \
    $$SRC/send/cyphalpublishwidget.cpp \
    $$SRC/decode/cyphal.cpp \
    $$SRC/bus/busconfig.cpp \
    $$SRC/bus/busconfigdialog.cpp \
    $$SRC/bus/rs485configwidget.cpp \
    $$SRC/bus/ethercatconfigwidget.cpp \
    $$SRC/record/recordfile.cpp \
    $$SRC/record/framerecorder.cpp \
    $$SRC/record/frameplayer.cpp \
    $$SRC/record/recordwidget.cpp

qtHaveModule(serialport) {
    QT += serialport
    DEFINES += HAVE_SERIALPORT
    HEADERS += $$SRC/device/slcandevice.h $$SRC/device/bytetransport.h \
               $$SRC/device/serialtransport.h $$SRC/device/u2cdevice.h $$PWD/../../protocol/u2c_proto.h
    SOURCES += $$SRC/device/slcandevice.cpp $$SRC/device/serialtransport.cpp $$SRC/device/u2cdevice.cpp
}

win32 {
    DEFINES += HAVE_WINUSB
    HEADERS += $$SRC/device/winusblink.h $$SRC/device/u2c2device.h $$SRC/device/u2c2command.h \
               $$SRC/device/otaclient.h $$SRC/dialogs/otadialog.h $$PWD/../../protocol/u2c2_proto.h
    SOURCES += $$SRC/device/winusblink.cpp $$SRC/device/u2c2device.cpp $$SRC/device/u2c2command.cpp \
               $$SRC/device/otaclient.cpp $$SRC/dialogs/otadialog.cpp
    LIBS += -lwinusb -lsetupapi
}
