QT += core gui qml quick quickcontrols2 dbus

CONFIG += c++17 release
TARGET = street-cleaner
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/scanner.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/scanner.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
