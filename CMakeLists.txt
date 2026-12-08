# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
cmake_minimum_required(VERSION 3.16)
set(SIXEL_SCREEN_BUILD_VERSION "0.1.0" CACHE STRING "Release version")
project(sixel-screen VERSION "${SIXEL_SCREEN_BUILD_VERSION}" LANGUAGES C)
option(SIXEL_SCREEN_BUILD_SHARED "Build the shared library alongside the archive" ON)
configure_file(cmake/sixel-screen-version.h.in include/sixel-screen-version.h @ONLY)
include_directories("${PROJECT_BINARY_DIR}/include")

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSIXEL REQUIRED IMPORTED_TARGET libsixel)
find_package(ZLIB REQUIRED)

# Compile the implementation once, keeping private symbols out of the DSO ABI.
add_library(sixel-screen-objects OBJECT src/version.c src/frame.c src/session.c src/input.c src/plain.c src/rgb24.c src/pacing.c src/scroll.c src/resize.c)
set_target_properties(sixel-screen-objects PROPERTIES
    POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
target_compile_features(sixel-screen-objects PRIVATE c_std_99)
target_include_directories(sixel-screen-objects PRIVATE include)
target_link_libraries(sixel-screen-objects PRIVATE PkgConfig::LIBSIXEL ZLIB::ZLIB)

set(install_targets sixel-screen-static)
if(SIXEL_SCREEN_BUILD_SHARED)
    add_library(sixel-screen SHARED $<TARGET_OBJECTS:sixel-screen-objects>)
    add_library(sixel-screen::sixel-screen ALIAS sixel-screen)
    set_target_properties(sixel-screen PROPERTIES
        VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
    target_link_libraries(sixel-screen PRIVATE PkgConfig::LIBSIXEL ZLIB::ZLIB)
    list(APPEND install_targets sixel-screen)
endif()
add_library(sixel-screen-static STATIC $<TARGET_OBJECTS:sixel-screen-objects>)
add_library(sixel-screen::sixel-screen-static ALIAS sixel-screen-static)
set_target_properties(sixel-screen-static PROPERTIES OUTPUT_NAME sixel-screen)
foreach(target IN LISTS install_targets)
    target_include_directories(${target} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
endforeach()
target_link_libraries(sixel-screen-static PRIVATE PkgConfig::LIBSIXEL ZLIB::ZLIB)
install(TARGETS ${install_targets} EXPORT sixel-screen-targets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/sixel-screen.h "${PROJECT_BINARY_DIR}/include/sixel-screen-version.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/sixel-screen)
file(RELATIVE_PATH pc_prefix_from_pcdir
    "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/pkgconfig"
    "${CMAKE_INSTALL_PREFIX}")
configure_file(sixel-screen.pc.in sixel-screen.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/sixel-screen.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

set(package_dir ${CMAKE_INSTALL_LIBDIR}/cmake/sixel-screen)
configure_package_config_file(cmake/sixel-screen-config.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/sixel-screen-config.cmake
    INSTALL_DESTINATION ${package_dir})
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/sixel-screen-config-version.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(EXPORT sixel-screen-targets NAMESPACE sixel-screen::
    DESTINATION ${package_dir})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/sixel-screen-config.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/sixel-screen-config-version.cmake
    DESTINATION ${package_dir})

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
