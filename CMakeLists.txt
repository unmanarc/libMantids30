cmake_minimum_required(VERSION 3.10)

##############################################################################################################################
# Vars and Versions:
set(SVERSION 3.0.0)
set(LIBPREFIX "Mantids30")

set(PROJECT_HOMEPAGE_URL "https://github.com/unmanarc/libMantids30")
set(PROJECT_CONTACT "Aaron G. Mizrachi P. <dev@unmanarc.com>")
##############################################################################################################################

##############################################################################################################################
# C++ Global Options Settings:
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS YES CACHE BOOL "Export all symbols")
#set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++0x")
#set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wextra -pedantic -Weverything -Wno-c++98-compat -Wno-padded -Wno-documentation -Wno-unused-macros -Wno-undef -Wno-unused-parameters -Wno-sign-conversion -Wno-unsafe-buffer-usage -Wdeprecated -Wconversion -Wshadow")
##############################################################################################################################

##############################################################################################################################
# CMAKE Options:
option(SSLRHEL7 "OpenSSL 1.1 For Red Hat 7.x provided by EPEL" OFF)
option(BUILD_SHARED_LIBS "Enable building the library as a shared library instead of a static one." ON)
option(MANTIDS30_BUILD_TESTS "Build Mantids30 integration tests." OFF)
option(MANTIDS30_BUILD_DB_MARIADB "Build the MariaDB backend when its dependencies are available." ON)
option(MANTIDS30_BUILD_DB_POSTGRESQL "Build the PostgreSQL backend when its dependencies are available." ON)
option(MANTIDS30_BUILD_DB_SQLITE3 "Build the SQLite3 backend when its dependencies are available." ON)

##############################################################################################################################

##############################################################################################################################
# Project Settings:
project(libMantids30)
project(${PROJECT_NAME} VERSION ${SVERSION} DESCRIPTION "Mini-Advanced Network Toolkit for Internet Services Development")

# Boost defaults to static libraries on Windows even when BUILD_SHARED_LIBS is
# enabled. MinGW distribution packages provide DLL import libraries separately
# from static archives. Respect an explicit dependency linkage selection.
if(WIN32 AND BUILD_SHARED_LIBS AND NOT DEFINED Boost_USE_STATIC_LIBS)
    set(Boost_USE_STATIC_LIBS OFF)
endif()
##############################################################################################################################

##############################################################################################################################
# Other CMake Global settings:
include(GNUInstallDirs)
##############################################################################################################################

# Install individual files without removing an existing installation. Package
# managers stage files through DESTDIR and manage obsolete headers themselves.

#############################################################################################################################
# Subprojects:
ADD_SUBDIRECTORY(Mantids30)
if(MANTIDS30_BUILD_TESTS)
    enable_testing()
    ADD_SUBDIRECTORY(tests/RuntimeSensing)
    ADD_SUBDIRECTORY(tests/CoreHelpers)
    ADD_SUBDIRECTORY(tests/CoreThreads)
    ADD_SUBDIRECTORY(tests/FastRPC1)
    ADD_SUBDIRECTORY(tests/CoreMemory)
    ADD_SUBDIRECTORY(tests/JSON)
    ADD_SUBDIRECTORY(tests/DB)
    ADD_SUBDIRECTORY(tests/MantidsLang)
    ADD_SUBDIRECTORY(tests/ClientHTTPv1)
    ADD_SUBDIRECTORY(tests/HTTPParser)
    ADD_SUBDIRECTORY(tests/WebRESTFul)
    ADD_SUBDIRECTORY(tests/ConfigBuilder)
    if(UNIX)
        ADD_SUBDIRECTORY(tests/ExecPool)
        ADD_SUBDIRECTORY(tests/RuntimeLogs)
        ADD_SUBDIRECTORY(tests/RuntimeService)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            ADD_SUBDIRECTORY(tests/Sockets)
        endif()
    endif()
endif()
#ADD_SUBDIRECTORY(devel)
#############################################################################################################################


# Packaging versions are maintained in rpm/*.spec and debian/changelog.
# Configuration must leave the source tree unchanged for distribution builds.
