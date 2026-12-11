%{?mingw_package_header}

%global upstream_name libMantids30
%global mingw_build_win32 1
%global mingw_build_win64 0
%global mingw_build_ucrt64 0

Name:           mingw-libMantids30
Version:        3.0.0
Release:        1%{?dist}
Summary:        MinGW Windows C++17 network and services toolkit
# Network/Interfaces uses GPL-2.0-only code on Windows.
License:        LGPL-3.0-only AND GPL-2.0-only
URL:            https://github.com/unmanarc/libMantids30
# Create this archive from the intended source revision; see docs/build/PACKAGING.md.
Source0:        %{upstream_name}-%{version}.tar.gz
BuildArch:      noarch

BuildRequires:  cmake >= 3.10
BuildRequires:  make
BuildRequires:  mingw32-filesystem >= 95
BuildRequires:  mingw32-gcc-c++
BuildRequires:  mingw32-boost >= 1.75
BuildRequires:  mingw32-openssl
BuildRequires:  mingw32-pkg-config
BuildRequires:  mingw32-postgresql
BuildRequires:  mingw32-sqlite

%description
libMantids30 provides networking, HTTP, JSON, JWT, database and service libraries.
This source package builds Windows libraries with Fedora's MinGW toolchain.

%package -n mingw32-libMantids30
Summary:        Windows 32-bit libraries and development files for libMantids30

%description -n mingw32-libMantids30
DLLs, import libraries, headers and pkg-config metadata for cross-compiling
Windows 32-bit applications on Fedora. Includes PostgreSQL and SQLite3 backends.

%{?mingw_debug_package}

%prep
%autosetup -n %{upstream_name}-%{version}

%build
# Fedora's MinGW macros isolate target headers, libraries and pkg-config from
# the host. MariaDB is disabled because no Fedora MinGW connector is required.
%mingw_cmake \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DBUILD_SHARED_LIBS=ON \
    -DBoost_USE_STATIC_LIBS=OFF \
    -DMANTIDS30_BUILD_TESTS=OFF \
    -DMANTIDS30_BUILD_DB_MARIADB=OFF \
    -DMANTIDS30_BUILD_DB_POSTGRESQL=ON \
    -DMANTIDS30_BUILD_DB_SQLITE3=ON
%mingw_make %{?_smp_mflags}

%install
%mingw_make install DESTDIR=%{buildroot}

%files -n mingw32-libMantids30
%license LICENSE
%doc README.md AUTHORS
%{mingw32_bindir}/libMantids30_*.dll
%{mingw32_includedir}/Mantids30/
%{mingw32_libdir}/libMantids30_*.dll.a
%{mingw32_libdir}/pkgconfig/Mantids30_*.pc

%changelog
* Thu Dec 03 2026 Aaron G. Mizrachi P. <dev@unmanarc.com> - 3.0.0-1
- Add Fedora MinGW packaging for Windows 32-bit libraries.
