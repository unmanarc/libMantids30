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

##############################################################################################################################

##############################################################################################################################
# Project Settings:
project(libMantids30)
project(${PROJECT_NAME} VERSION ${SVERSION} DESCRIPTION "Mini-Advanced Network Toolkit for Internet Services Development")
##############################################################################################################################

##############################################################################################################################
# Other CMake Global settings:
include(GNUInstallDirs)
##############################################################################################################################

##############################################################################################################################
# Clean previous Mantids30 installation directory before installing:
install(CODE [[
    message(STATUS "Removing previous Mantids30 installation directory: ${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_INCLUDEDIR}/Mantids30")
    file(REMOVE_RECURSE "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_INCLUDEDIR}/Mantids30")
]])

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


#############################################################################################################################
# Update version in spec.:

# File where %define version is located
set(SPEC_FILE "${CMAKE_SOURCE_DIR}/rpm/build.spec")

# Create a temporary file
file(WRITE ${CMAKE_BINARY_DIR}/temp_build_spec.txt "")

# Read the original file line by line
file(STRINGS ${SPEC_FILE} SPEC_LINES)

foreach(LINE ${SPEC_LINES})
    # Find the line containing %define version and replace it with SVERSION value
    if("${LINE}" MATCHES "^%define version .*$")
        file(APPEND ${CMAKE_BINARY_DIR}/temp_build_spec.txt "%define version ${SVERSION}\n")
    else()
        file(APPEND ${CMAKE_BINARY_DIR}/temp_build_spec.txt "${LINE}\n")
    endif()
endforeach()

# Replace the original file with the temporary one
file(RENAME ${CMAKE_BINARY_DIR}/temp_build_spec.txt ${SPEC_FILE})
