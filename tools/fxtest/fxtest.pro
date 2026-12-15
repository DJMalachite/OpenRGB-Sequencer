# Headless render test for every effect (not part of the plugin build)
QT += core gui
CONFIG += console c++17
CONFIG -= app_bundle
TEMPLATE = app
TARGET = fxtest
ROOT = $$PWD/../..
OPENRGB_SDK = $$ROOT/sdk/OpenRGB
INCLUDEPATH += $$OPENRGB_SDK $$OPENRGB_SDK/dependencies/json $$OPENRGB_SDK/RGBController $$ROOT $$ROOT/Core $$ROOT/Effects
HEADERS += $$files($$ROOT/Core/*.h) $$files($$ROOT/Effects/*.h)
SOURCES += main.cpp $$files($$ROOT/Core/*.cpp) $$files($$ROOT/Effects/*.cpp)
DESTDIR = release
OBJECTS_DIR = _obj
MOC_DIR = _moc
win32:QMAKE_CXXFLAGS += /utf-8 /bigobj /MP /EHa
win32:LIBS += -lole32 -luser32 -lgdi32 -lwinmm -lmfplat -lmfreadwrite -lmfuuid -lshlwapi
win32:DEFINES += WIN32 _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX _USE_MATH_DEFINES
