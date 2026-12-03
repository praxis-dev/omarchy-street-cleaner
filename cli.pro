# The commands: no window libraries, so each look from the bar starts fast.
QT = core dbus

CONFIG += c++17 release cmdline
TARGET = street-cleaner
TEMPLATE = app

HEADERS += src/backend.h src/scanner.h
SOURCES += src/cli.cpp src/backend.cpp src/scanner.cpp
RESOURCES += src/cli.qrc
