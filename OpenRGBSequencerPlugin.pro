#-----------------------------------------------------------------------------------------------#
# OpenRGB Sequencer Plugin                                                                      #
#                                                                                               #
#   A Vixen 3 style timeline light sequencer for OpenRGB.                                       #
#   Effect algorithms are ported from Vixen 3 (Copyright Vixen Team, BSD-style licence, see    #
#   THIRD_PARTY_NOTICES.md).                                                                    #
#-----------------------------------------------------------------------------------------------#

QT += core gui widgets

DEFINES  += OPEN_RGB_SEQUENCER_PLUGIN_LIBRARY
TEMPLATE  = lib
TARGET    = OpenRGBSequencerPlugin

CONFIG += plugin silent c++17

#-----------------------------------------------------------------------------------------------#
# Metadata                                                                                      #
#-----------------------------------------------------------------------------------------------#
MAJOR       = 1
MINOR       = 0
VERSION_STR = $$MAJOR"."$$MINOR

DEFINES +=                                                                                      \
    SEQ_VERSION_STRING=\\"\"\"$$VERSION_STR\\"\"\"                                              \

#-----------------------------------------------------------------------------------------------#
# OpenRGB Plugin SDK: the few headers the plugin needs, bundled in sdk/ (see sdk/README.md)   #
#-----------------------------------------------------------------------------------------------#
OPENRGB_SDK = $$PWD/sdk/OpenRGB

INCLUDEPATH +=                                                                                  \
    $$OPENRGB_SDK                                                                               \
    $$OPENRGB_SDK/dependencies/json                                                             \
    $$OPENRGB_SDK/RGBController                                                                 \
    $$PWD                                                                                       \
    $$PWD/Core                                                                                  \
    $$PWD/Effects                                                                               \
    $$PWD/UI                                                                                    \

HEADERS +=                                                                                      \
    $$files(*.h)                                                                                \
    $$files(Core/*.h)                                                                           \
    $$files(Effects/*.h)                                                                        \
    $$files(UI/*.h)                                                                             \

SOURCES +=                                                                                      \
    $$files(*.cpp)                                                                              \
    $$files(Core/*.cpp)                                                                         \
    $$files(Effects/*.cpp)                                                                      \
    $$files(UI/*.cpp)                                                                           \

RESOURCES += resources.qrc

#-----------------------------------------------------------------------------------------------#
# Windows                                                                                       #
#-----------------------------------------------------------------------------------------------#
win32:CONFIG += QTPLUGIN

win32:CONFIG(debug, debug|release) {
    DESTDIR = debug
}
win32:CONFIG(release, debug|release) {
    DESTDIR = release
}

win32:OBJECTS_DIR = _intermediate_$$DESTDIR/.obj
win32:MOC_DIR     = _intermediate_$$DESTDIR/.moc
win32:RCC_DIR     = _intermediate_$$DESTDIR/.qrc
win32:UI_DIR      = _intermediate_$$DESTDIR/.ui

win32:QMAKE_CXXFLAGS += /utf-8 /bigobj /MP

win32:LIBS +=                                                                                   \
    -lole32                                                                                     \
    -luser32                                                                                    \
    -lgdi32                                                                                     \
    -lwinmm                                                                                     \
    -lmfplat                                                                                    \
    -lmfreadwrite                                                                               \
    -lmfuuid                                                                                    \
    -lshlwapi                                                                                   \

win32:DEFINES +=                                                                                \
    _MBCS                                                                                       \
    WIN32                                                                                       \
    _CRT_SECURE_NO_WARNINGS                                                                     \
    WIN32_LEAN_AND_MEAN                                                                         \
    NOMINMAX                                                                                    \
    _USE_MATH_DEFINES                                                                           \

unix:!macx {
    QMAKE_CXXFLAGS += -std=c++17 -Wno-psabi
}
