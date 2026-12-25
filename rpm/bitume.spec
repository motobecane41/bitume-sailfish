Name:       bitume
Summary:    Two-button retro road racer
Version:    1.0
Release:    2
License:    GPLv3+
Source0:    %{name}-%{version}.tar.bz2
BuildRequires:  pkgconfig(sdl2)
BuildRequires:  desktop-file-utils

%description
Bitume: retro pseudo-3D road racer played with two buttons, left and right
halves of the screen. Six landscapes, traffic, checkpoints.

%prep
%setup -q -n %{name}-%{version}

%build
make clean
make %{?_smp_mflags} CFLAGS="%{optflags}"

%install
install -D -m 755 bitume %{buildroot}%{_bindir}/bitume
install -D -m 644 bitume.desktop %{buildroot}%{_datadir}/applications/bitume.desktop
for s in 86 108 128 172; do
  install -D -m 644 icons/${s}x${s}/bitume.png \
    %{buildroot}%{_datadir}/icons/hicolor/${s}x${s}/apps/bitume.png
done
desktop-file-install --delete-original \
  --dir %{buildroot}%{_datadir}/applications \
  %{buildroot}%{_datadir}/applications/*.desktop

%files
%defattr(-,root,root,-)
%{_bindir}/bitume
%{_datadir}/applications/bitume.desktop
%{_datadir}/icons/hicolor/*/apps/bitume.png
