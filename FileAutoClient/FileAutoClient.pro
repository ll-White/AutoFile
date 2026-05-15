TEMPLATE = app
CONFIG += c++11
QT += core network widgets

TARGET = FileAutoClient
DESTDIR = $$PWD/bin

INCLUDEPATH += $$PWD \
               $$PWD/src \
               ../common

LIBS += -L../common/lib -lFileAutoCommon

SOURCES += \
    src/main.cpp \
    src/FaClientMainWindow.cpp \
    src/FaTcpClient.cpp

HEADERS += \
    src/FaClientMainWindow.h \
    src/FaTcpClient.h
