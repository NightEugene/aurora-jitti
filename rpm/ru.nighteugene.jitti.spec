Name:       ru.nighteugene.jitti
Summary:    Джитти — неофициальный клиент Jitsi Meet для ОС Аврора
Version:    1.0.0
Release:    22
License:    BSD-3-Clause AND Apache-2.0
Packager:   nighteugene <nighteugene@ya.ru>
Group:      Applications/Internet
URL:        https://github.com/NightEugene/aurora-jitti
Source0:    %{name}-%{version}.tar.bz2
BuildRequires: pkgconfig(auroraapp)
BuildRequires: pkgconfig(runtime-manager-qt5)
BuildRequires: pkgconfig(Qt5DBus)
BuildRequires: pkgconfig(Qt5Multimedia)
BuildRequires: pkgconfig(Qt5Core)
BuildRequires: pkgconfig(Qt5Gui)
BuildRequires: pkgconfig(Qt5Qml)
BuildRequires: pkgconfig(Qt5Quick)
BuildRequires: pkgconfig(Qt5Network)
BuildRequires: pkgconfig(libpulse)
BuildRequires: pkgconfig(libwebrtc)
BuildRequires: pkgconfig(openssl)
BuildRequires: pkgconfig(streamcamera)
BuildRequires: pkgconfig(streamcamera-qt5)
Requires:   libkeepalive
Requires:   qt5-qtdeclarative-import-sensors
Requires:   sailfishsilica-qt5 >= 0.10.9

%description
Нативное приложение для подключения к видеоконференциям Jitsi на ОС Аврора.

%prep
%autosetup

%build
%qmake5
%make_build

%install
%make_install INSTALL_ROOT=%{buildroot}

%files
%defattr(-,root,root,-)
%{_bindir}/%{name}
%{_datadir}/%{name}
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/*/apps/%{name}.png
