TARGET = ru.nighteugene.jitti
CONFIG += auroraapp link_pkgconfig
QMAKE_CXXFLAGS += -fno-rtti
QT += multimedia dbus core gui qml quick network xml concurrent
PKGCONFIG += runtime-manager-qt5 libpulse libwebrtc streamcamera streamcamera-qt5

SOURCES += \
    src/main.cpp \
    src/persistentlog.cpp \
    src/persistentsettings.cpp \
    src/audioinputcontroller.cpp \
    src/roomprotocolprobe.cpp \
    src/roompolls.cpp \
    src/appcontroller.cpp \
    src/roomhistory.cpp \
    src/camerapreviewsession.cpp \
    src/serverconfig.cpp \
    src/jingleaudiooffer.cpp \
    src/audioanswerprobe.cpp \
    src/audiosession.cpp \
    src/videoframeprovider.cpp \
    src/jingleaudioanswer.cpp \
    src/xmppconnection.cpp \
    src/xmppwebsocket.cpp

HEADERS += \
    src/meetinglink.h \
    src/persistentlog.h \
    src/keyboardgesture.h \
    src/notificationsounds.h \
    src/persistentsettings.h \
    src/appcontroller.h \
    src/audioinputcontroller.h \
    src/roomhistory.h \
    src/camerapreviewsession.h \
    src/roomprotocolprobe.h \
    src/roompolls.h \
    src/serverconfig.h \
    src/jingleaudiooffer.h \
    src/audioanswerprobe.h \
    src/audiosession.h \
    src/videoframeprovider.h \
    src/jingleaudioanswer.h \
    src/xmppconnection.h \
    src/xmppwebsocket.h

DISTFILES += \
    qml/main.qml \
    rpm/ru.nighteugene.jitti.spec \
    ru.nighteugene.jitti.desktop

RESOURCES += qml.qrc

target.path = /usr/bin
desktop.path = /usr/share/applications
desktop.files = ru.nighteugene.jitti.desktop

icon172.path = /usr/share/icons/hicolor/172x172/apps
icon172.files = icons/172x172/apps/ru.nighteugene.jitti.png
icon128.path = /usr/share/icons/hicolor/128x128/apps
icon128.files = icons/128x128/apps/ru.nighteugene.jitti.png
icon108.path = /usr/share/icons/hicolor/108x108/apps
icon108.files = icons/108x108/apps/ru.nighteugene.jitti.png
icon86.path = /usr/share/icons/hicolor/86x86/apps
icon86.files = icons/86x86/apps/ru.nighteugene.jitti.png
INSTALLS += desktop icon172 icon128 icon108 icon86

coverIcons.path = /usr/share/$${TARGET}/icons
coverIcons.files = assets/icons/cover-video-on.svg assets/icons/cover-video-off.svg assets/icons/cover-mic.svg assets/icons/cover-mute.svg assets/icons/cover-cancel.svg assets/icons/cover-play.svg
INSTALLS += coverIcons

reactionLicenses.path = /usr/share/$${TARGET}/licenses/reactions
reactionLicenses.files = assets/reactions/LICENSE.txt assets/reactions/ATTRIBUTION.txt
soundLicenses.path = /usr/share/$${TARGET}/licenses/sounds
soundLicenses.files = sounds/jitsi/ATTRIBUTION.txt sounds/jitsi/LICENSE
INSTALLS += reactionLicenses soundLicenses

jitsiSoundLicenses.path = /usr/share/$${TARGET}/licenses/sounds/jitsi
jitsiSoundLicenses.files = sounds/jitsi/LICENSE sounds/jitsi/ATTRIBUTION.txt
INSTALLS += jitsiSoundLicenses

projectLicense.path = /usr/share/$${TARGET}/licenses
projectLicense.files = LICENSE
INSTALLS += projectLicense
