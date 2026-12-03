QT += core gui quick quickcontrols2 testlib dbus
CONFIG += c++17 testcase
TARGET = street-cleaner_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/scanner.h ../src/theme.h ../src/translator.h
SOURCES += street-cleaner_tests.cpp ../src/backend.cpp ../src/scanner.cpp ../src/theme.cpp ../src/translator.cpp
RESOURCES += ../src/resources.qrc
