cmake_minimum_required(VERSION 3.10)
project(Mantids30_Runtime_Sensing VERSION ${SVERSION} DESCRIPTION "Mantids30 periodic data sensing and resource histories")

set(LIB_NAME Mantids30_Runtime_Sensing)
set(EDV_INCLUDE_FILES resource_sensing.h resource_sample_json.h)
add_library(${LIB_NAME} ${EDV_INCLUDE_FILES} resource_sensing.cpp resource_sample_json.cpp)
set_target_properties(${LIB_NAME} PROPERTIES VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR} PUBLIC_HEADER "${EDV_INCLUDE_FILES}")
target_include_directories(${LIB_NAME} PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../..>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
find_package(Threads REQUIRED)
find_package(Boost REQUIRED COMPONENTS json)
target_link_libraries(${LIB_NAME} PUBLIC Mantids30_Core_Helpers Boost::json PRIVATE Threads::Threads)
configure_file(genericlib.pc.in "${LIB_NAME}.pc" @ONLY)
install(TARGETS ${LIB_NAME}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT bin
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT lib
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT lib
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Mantids30/Runtime/Sensing COMPONENT dev)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${LIB_NAME}.pc" DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/pkgconfig)
