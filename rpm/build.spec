%define name libMantids30
%define version 3.0.0
%define build_timestamp %{lua: print(os.date("%Y%m%d"))}
Name:           %{name}
Version:        %{version}
Release:        %{build_timestamp}.el%{?rhel}.git%{?dist}
Summary:        Mini-Advanced C++17 Network Toolkit for Internet Services Development
License:        LGPLv3
URL:            https://github.com/unmanarc/libMantids30
Source0:        https://github.com/unmanarc/libMantids30/archive/master.tar.gz#/%{name}-%{version}-%{build_timestamp}.tar.gz
Group:          Development/Libraries
# --- DEPRECATE RHEL6: Minimum supported is RHEL 7 ---
# RHEL 6 support has been removed (EOL November 2024)
# NOTE: RHEL 7 is deprecated (EOL November 2024). The RHEL 7 build path
# (scl-utils, devtoolset-9, openssl11, SSLRHEL7) is kept for in-tree builds
# only; new packages are produced for RHEL 8+ and Fedora.
# Debug packages are automatically handled on RHEL 8+ and Fedora 33+
%if 0%{?rhel} == 7
%define debug_package %{nil}
%endif
%if 0%{?rhel} >= 8
%define debug_package %{nil}
%endif
%if 0%{?fedora} >= 33
%define debug_package %{nil}
%endif
# Build dependencies
%if 0%{?rhel} == 7
BuildRequires:  scl-utils-build
BuildRequires:  devtoolset-9-gcc
BuildRequires:  devtoolset-9-gcc-c++
BuildRequires:  cmake3
BuildRequires:  pkgconfig
%else
BuildRequires:  cmake >= 3.10
BuildRequires:  pkg-config
BuildRequires:  gcc-c++ >= 8
%endif
# Common build dependencies
# Boost.JSON headers:
#   RHEL 8: base boost-devel is 1.66 (no JSON); use EPEL's boost1.78-devel.
#   RHEL 9/10: boost-devel ships JSON headers; boost-json ships the shared library.
#   Fedora: boost-devel includes the JSON headers and CMake configuration.
BuildRequires:  boost-devel
BuildRequires:  boost-static
%if 0%{?rhel} == 8
BuildRequires:  boost1.78-devel
%endif
%if 0%{?rhel} >= 9
# CMake's imported Boost::json target needs the runtime library during linking.
BuildRequires:  boost-json
%endif
BuildRequires:  openssl-devel
BuildRequires:  sqlite-devel
BuildRequires:  postgresql-devel
BuildRequires:  mariadb-devel
# Runtime dependencies
# libboost_json.so ships in boost-json on RHEL 9/10 and Fedora, and in the
# boost1.78 runtime on RHEL 8.
Requires:       boost
%if 0%{?rhel} >= 9 || 0%{?fedora}
Requires:       boost-json
%endif
Requires:       boost-regex
Requires:       boost-thread
Requires:       openssl
# RHEL 7 specific: may need openssl11 from EPEL if using SSLRHEL7
%if 0%{?rhel} == 7
BuildRequires:  openssl11-devel
Requires:       openssl11
%endif
%description
This package contains a C++17 framework library for services and network-based projects.
Minimum supported platform: RHEL/CentOS 7 (RHEL 6 is deprecated and no longer supported).
%package sqlite
Summary:        C++17 Framework Library SQLite Extensions
Group:          Development/Libraries
Provides:       %{name}-sqlite
Requires:       %{name}
Requires:       sqlite
%description sqlite
This package contains the SQLite3 extensions for libMantids.
%package postgresql
Summary:        C++17 Framework Library PostgreSQL Extensions
Group:          Development/Libraries
Provides:       %{name}-postgresql
Requires:       %{name}
Requires:       postgresql-devel
Requires:       postgresql-libs
%description postgresql
This package contains the PostgreSQL extensions for libMantids.
%package mariadb
Summary:        C++17 Framework Library MariaDB Extensions
Group:          Development/Libraries
Provides:       %{name}-mariadb
Requires:       %{name}
Requires:       mariadb-devel
Requires:       mariadb-libs
%description mariadb
This package contains the MariaDB extensions for libMantids.
%package devel
Summary:        C++17 Framework Library development files
Group:          Development/Libraries
Provides:       %{name}-devel
Requires:       %{name}
%define cmake cmake
%if 0%{?rhel} == 7
%define cmake cmake3
%endif
%description devel
This package contains necessary header files and pkg-config files for %{name} development.
%prep
%autosetup -n %{name}-master
%build
mkdir -p build
cd build
%if 0%{?rhel} == 7
export PATH=/opt/rh/devtoolset-9/root/usr/bin:$PATH
export LD_LIBRARY_PATH=/opt/rh/devtoolset-9/root/usr/lib64:/opt/rh/devtoolset-9/root/usr/lib:$LD_LIBRARY_PATH
export CC=/opt/rh/devtoolset-9/root/usr/bin/gcc
export CXX=/opt/rh/devtoolset-9/root/usr/bin/g++
%{cmake} .. -DCMAKE_VERBOSE_MAKEFILE:BOOL=ON -DCMAKE_INSTALL_PREFIX:PATH=/usr -DBUILD_SHARED_LIBS=ON -DCMAKE_BUILD_TYPE=MinSizeRel -DSSLRHEL7=ON .
%else
%{cmake} .. -DCMAKE_VERBOSE_MAKEFILE:BOOL=ON -DCMAKE_INSTALL_PREFIX:PATH=/usr -DBUILD_SHARED_LIBS=ON -DCMAKE_BUILD_TYPE=MinSizeRel
%endif
make %{?_smp_mflags}
%clean
rm -rf $RPM_BUILD_ROOT
%install
rm -rf $RPM_BUILD_ROOT
# Symlink workarounds for certain architectures and distros
%if 0%{?fedora} >= 33
ln -s . %{_host}
%endif
%if 0%{?rhel} >= 9
ln -s . %{_host}
ln -s . redhat-linux-build
%endif
%if "%{_host}" == "powerpc64le-redhat-linux-gnu"
ln -s . ppc64le-redhat-linux-gnu
%endif
%if "%{_host}" == "s390x-ibm-linux-gnu"
ln -s . s390x-redhat-linux-gnu
%endif
DESTDIR=%{buildroot} %{cmake} --install build
%files
%doc
%{_libdir}/libMantids30_*
%exclude %{_libdir}/libMantids30_DB_SQLite3*
%exclude %{_libdir}/libMantids30_DB_PostgreSQL*
%exclude %{_libdir}/libMantids30_DB_MariaDB*
%files devel
/usr/include/Mantids30*
%{_libdir}/pkgconfig/Mantids30*
%files sqlite
%{_libdir}/libMantids30_DB_SQLite3*
%files postgresql
%{_libdir}/libMantids30_DB_PostgreSQL*
%files mariadb
%{_libdir}/libMantids30_DB_MariaDB*
%changelog
* Thu Dec 10 2026 Aaron G. Mizrachi P. <dev@unmanarc.com> - 3.0.0
- Require boost-json at build time and runtime on RHEL 9/10 to provide
  the shared library referenced by Boost::json.
- Drop nonexistent Fedora boost-json-devel build dependency; boost-devel
  provides the Boost.JSON headers and development libraries.
* Mon Nov 9 2026 Aaron G. Mizrachi P. <dev@unmanarc.com> - 3.0.0
- Fix Boost.JSON package names: boost1.78-devel (EPEL) on RHEL 8, boost-devel
  on RHEL 9/10, boost-json-devel on Fedora
- Deprecate RHEL 7 (EOL November 2024); RHEL 7 build path kept for in-tree builds
* Thu Jun 18 2026 Aaron G. Mizrachi P. <dev@unmanarc.com> - 3.0.0
- Deprecate RHEL 6 support (EOL November 2024)
- Update C++ standard from C++11 to C++17 in spec metadata
- Simplify cmake configuration (removed cmake3 define for RHEL 6/7)
- Add minimum cmake version requirement (>= 3.10)
- Add pkg-config as build requirement
- Update summary to reflect C++17 standard
