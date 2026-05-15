TEMPLATE = app
CONFIG += console c++11
QT += core network sql

TARGET = FileAutoServer
DESTDIR = $$PWD/bin

INCLUDEPATH += $$PWD \
               $$PWD/src \
               ../common

LIBS += -L../common/lib -lFileAutoCommon

SOURCES += \
    src/main.cpp \
    src/FaDatabaseInitializer.cpp \
    src/FaClientConnection.cpp \
    src/FaTcpServer.cpp \
    src/FaNodeRegistryService.cpp \
    src/FaRepoService.cpp \
    src/FaTransferTaskService.cpp

HEADERS += \
    src/FaDatabaseConfig.h \
    src/FaDatabaseInitializer.h \
    src/FaClientConnection.h \
    src/FaTcpServer.h \
    src/FaNodeRegistryService.h \
    src/FaRepoService.h \
    src/FaTransferTaskService.h
