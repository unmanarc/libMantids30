# Building on Windows with MSYS2 / MinGW64

libMantids30 builds with the MinGW64 toolchain from [MSYS2](https://www.msys2.org/).

For cross-compilation to Windows 64-bit with MinGW64 on Fedora and RPM packaging, see
[distribution packaging](PACKAGING.md#fedora-windows-64-bit-rpm).

## Install the toolchain and dependencies

Open an **MSYS2 MSYS** shell and update the base system:

```bash
pacman -Syu
```

Close and reopen the shell, then install the compiler, build tools and libraries:

```bash
pacman -S --needed base-devel \
    mingw-w64-x86_64-toolchain \
    mingw-w64-x86_64-cmake \
    mingw-w64-x86_64-ninja \
    mingw-w64-x86_64-pkgconf \
    mingw-w64-x86_64-boost \
    mingw-w64-x86_64-openssl \
    mingw-w64-x86_64-boost
```

Optional database backends:

```bash
pacman -S --needed mingw-w64-x86_64-sqlite3 \
    mingw-w64-x86_64-postgresql \
    mingw-w64-x86_64-mariadb-connector-c
```

## Build from the MINGW64 shell

```bash
cmake -S . -B ../libMantids30-BuildWin64 -G "MinGW Makefiles" \
      -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_SHARED_LIBS=ON \
      -DCMAKE_INSTALL_PREFIX=C:/osslibs \
      -DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe \
      -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe
cmake --build ../libMantids30-BuildWin64 --parallel
cmake --install ../libMantids30-BuildWin64
```

Adjust the MSYS2 installation path if it is not `C:/msys64`, and replace `C:/osslibs` with
your preferred installation prefix.

## Notes

- Callback helpers use `MANTIDS30_CALLBACK(callback, args...)` and
  `MANTIDS30_CALLBACK_B(callback, fallback, args...)`. The project prefix keeps
  the Windows `CALLBACK` calling convention macro available.
- Error log messages use `LogLevel::ERR` (numeric value `0x4`). Replace existing
  `LogLevel::ERROR` and `Logs::ERROR` references with `ERR`; the old name conflicts
  with the Windows `ERROR` macro. WebSocket content validation likewise uses
  `FrameContent::ValidationResult::ERR` instead of `ValidationResult::ERROR`.
- Cookie policies use `Cookie::SameSitePolicy::STRICT_MODE` instead of `STRICT`,
  which also conflicts with a Windows macro. Its numeric value remains `2`, and
  the serialized HTTP attribute remains `SameSite=Strict`.
- HTTP endpoint methods use `Method::_GET`, `Method::_POST`, `Method::_PUT`,
  `Method::_DELETE` and `Method::_PATCH`. The consistent prefix avoids the Windows
  `DELETE` access-right macro. Numeric values and HTTP verb strings are preserved.
- SQLite journal deletion uses `SQLConnector_SQLite3::PragmaJournalMode::DELETE_MODE`
  instead of `DELETE`. Empty JSON expression operands use
  `AtomicExpressionSide::Type::VOID_VALUE` instead of `VOID`. These names avoid
  Windows macros and preserve their numeric values and behavior.
- Shared Windows builds select shared Boost libraries by default. Set
  `Boost_USE_STATIC_LIBS` explicitly to override the dependency linkage.
- `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS` is enabled by the top level `CMakeLists.txt`, so no
  `.def` files are required.
- The `Network/Interfaces` component uses `tap-windows.h` and is therefore licensed under
  **GPLv2** on WIN32. Installing a TAP adapter requires administrator privileges.
- Static builds (`-DBUILD_SHARED_LIBS=OFF`) work but require the static variants of Boost
  and OpenSSL, which MSYS2 ships as separate `*-static` packages.
