TEMPLATE = lib
CONFIG += staticlib c++11
QT += core network sql

TARGET = FileAutoCommon
DESTDIR = $$PWD/lib

INCLUDEPATH += $$PWD

SOURCES += \
    config/FaConfigFile.cpp \
    log/FaLogger.cpp \
    protocol/FaBinaryFrameCodec.cpp \
    protocol/FaJsonUtil.cpp \
    protocol/FaProtocolTypes.cpp \
    protocol/FaRequestId.cpp

HEADERS += \
    config/FaConfigFile.h \
    log/FaLogger.h \
    protocol/FaBinaryFrameCodec.h \
    protocol/FaJsonUtil.h \
    protocol/FaProtocolTypes.h \
    protocol/FaRequestId.h
