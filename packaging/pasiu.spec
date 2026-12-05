Name:           pasiu
Version:        0.9.0
Release:        1%{?dist}
Summary:        Photo layout, poster printing and scanning
License:        LicenseRef-Pasiu AND LGPL-3.0-or-later
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  desktop-file-utils
BuildRequires:  gcc-c++
BuildRequires:  python3
%if 0%{?suse_version}
BuildRequires:  ninja
BuildRequires:  qt6-base-devel >= 6.4
Requires:       libQt6Svg6
Recommends:     qt6-imageformats
Suggests:       sane-backends
%else
BuildRequires:  ninja-build
BuildRequires:  qt6-qtbase-devel >= 6.4
Requires:       qt6-qtsvg >= 6.4
Recommends:     qt6-qtimageformats
Suggests:       sane-backends
%endif

%description
An editor for printing photos at physical dimensions, arranging collages,
splitting posters into overlapping sheets and importing scans from system
or network scanners.

%prep
%autosetup

%build
cmake -S . -B build -G Ninja -DCMAKE_INSTALL_PREFIX=%{_prefix} -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel %{_smp_build_ncpus}

%check
ctest --test-dir build --output-on-failure

%install
DESTDIR=%{buildroot} cmake --install build
desktop-file-validate %{buildroot}%{_datadir}/applications/pasiu.desktop

%files
%doc README.md
%license assets/breeze-icons/COPYING-ICONS
%{_bindir}/pasiu
%{_datadir}/applications/pasiu.desktop
%{_datadir}/icons/hicolor/256x256/apps/pasiu.png
%{_datadir}/pasiu

%changelog
* Fri Dec 04 2026 Pasiu - 0.9.0-1
- Add adjustable cropping and undo and redo for photo and layout edits.

* Mon Nov 30 2026 Pasiu - 0.8.0-1
- Add macOS support and cross-platform packages.

* Sun Nov 29 2026 Pasiu - 0.7.0-1
- Add native Windows printing and scanning alongside the Fedora edition.

* Sat Nov 28 2026 Pasiu - 0.6.0-1
- Rotate imported photos and scans individually, including calibrated and collage photos.
- Start collages with two photos per sheet and add automatic and photo-print layouts.

* Sat Nov 28 2026 Pasiu - 0.5.1-1
- Align the reference scale button and make measurement text selectable with native hover cursors.

* Sat Nov 28 2026 Pasiu - 0.5.0-1
- Add photo collages with physical tile dimensions, margins, fitting and cropping.
- Edit reference lengths beside the measurement in the preview or sidebar.
- Add a system scanner picker, advanced eSCL and SANE connections and export diagnostics.

* Sat Nov 28 2026 Pasiu - 0.4.0-1
- Calibrate photo size from a line or square selected on the image.
- Export color or grayscale PDF, PNG and JPEG as files or raster ZIP archives.
- Add RAW and LPD printing, local CUPS queues and printer and scanner choices.
- Detect USB devices and support direct printing via the Linux usblp driver.

* Fri Nov 27 2026 Pasiu - 0.3.3-1
- Add dark and light themes with matching KDE Breeze icons.

* Fri Nov 27 2026 Pasiu - 0.3.2-1
- Support poster layouts up to 65,535 sheets and simplify dense previews.

* Fri Nov 27 2026 Pasiu - 0.3.1-1
- Use the KDE file chooser in the AppImage on Plasma.

* Fri Nov 27 2026 Pasiu - 0.3.0-1
- Add photo drag and drop, device discovery and a simpler layout.

* Fri Nov 27 2026 Pasiu - 0.2.0-1
- Add English and Polish, paper and scan sizes, and dimension lines.

* Fri Nov 27 2026 Pasiu - 0.1.0-1
- Initial package.
