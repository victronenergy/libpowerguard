QT += core
QT -= gui
CONFIG += console c++17 debug exceptions_off

TEMPLATE = app

SOURCES += \
    powerguard_test.cpp

include(../src/powerguard.pri)
include(../../ext/veutil/src/qt/veqitem.pri)

QMAKE_CXXFLAGS += --coverage
QMAKE_LFLAGS += --coverage

LIBS += -lgtest -lgtest_main -pthread

TARGET = powerguard-tests
