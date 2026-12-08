# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
add_executable(test_version version.c)
if(SIXEL_SCREEN_BUILD_SHARED)
    target_link_libraries(test_version PRIVATE sixel-screen::sixel-screen)
else()
    target_link_libraries(test_version PRIVATE sixel-screen::sixel-screen-static)
endif()
target_compile_definitions(test_version PRIVATE
    EXPECTED_VERSION="${PROJECT_VERSION}")
add_test(NAME version COMMAND test_version)

add_executable(test_frame_contract frame_contract.c)
target_link_libraries(test_frame_contract PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_frame_contract PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME frame_contract COMMAND test_frame_contract)

# The remaining fixtures drive Linux PTYs and inspect ELF binaries.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SIXEL_SCREEN_BUILD_SHARED)
    return()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(test_plus_resize plus_resize.c)
target_link_libraries(test_plus_resize PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plus_resize PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME plus_resize COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/plus_resize.py $<TARGET_FILE:test_plus_resize>
    ${PROJECT_BINARY_DIR}/resize-evidence)
set_tests_properties(plus_resize PROPERTIES TIMEOUT 40)
add_executable(test_plus_scroll plus_scroll.c)
target_link_libraries(test_plus_scroll PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plus_scroll PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME plus_scroll COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/plus_scroll.py $<TARGET_FILE:test_plus_scroll>
    ${PROJECT_BINARY_DIR}/scroll-evidence)
set_tests_properties(plus_scroll PROPERTIES TIMEOUT 30)
add_executable(test_plus_ack plus_ack.c)
target_link_libraries(test_plus_ack PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plus_ack PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_executable(test_plus_ack_clock plus_ack_clock.c ${PROJECT_SOURCE_DIR}/src/pacing.c)
target_link_libraries(test_plus_ack_clock PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plus_ack_clock PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(test_plus_ack_clock PRIVATE SS_TEST_ACK_CLOCK=1)
add_test(NAME plus_ack COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/plus_ack.py $<TARGET_FILE:test_plus_ack>
    $<TARGET_FILE:test_plus_ack_clock> ${PROJECT_BINARY_DIR}/ack-evidence)
set_tests_properties(plus_ack PROPERTIES TIMEOUT 30)
add_executable(test_plus_frames plus_frames.c)
target_link_libraries(test_plus_frames PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plus_frames PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME plus_frames COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/plus_frames.py $<TARGET_FILE:test_plus_frames>
    ${PROJECT_BINARY_DIR}/plus-evidence)
set_tests_properties(plus_frames PROPERTIES TIMEOUT 30)
add_executable(test_plain_frames plain_frames.c)
target_link_libraries(test_plain_frames PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plain_frames PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_executable(test_plain_oracle plain_oracle.c)
target_link_libraries(test_plain_oracle PRIVATE PkgConfig::LIBSIXEL)
add_executable(test_plain_damage plain_damage.c)
target_link_libraries(test_plain_damage PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_plain_damage PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME plain_frames COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/plain_frames.py $<TARGET_FILE:test_plain_frames>
    $<TARGET_FILE:test_plain_oracle> ${PROJECT_BINARY_DIR}/plain-evidence
    $<TARGET_FILE:test_plain_damage>)
set_tests_properties(plain_frames PROPERTIES TIMEOUT 30)
add_executable(test_session session_probe.c)
target_link_libraries(test_session PRIVATE sixel-screen::sixel-screen)
# This private executable alone supplies a candidate implementation table.
# No switch, setter or test symbol is compiled into either installed library.
add_executable(test_session_matrix session_probe.c
    ${PROJECT_SOURCE_DIR}/src/session.c ${PROJECT_SOURCE_DIR}/src/input.c)
target_include_directories(test_session_matrix PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_features(test_session_matrix PRIVATE c_std_99)
target_compile_definitions(test_session_matrix PRIVATE SS_TEST_CAPABILITIES=1)
target_link_libraries(test_session_matrix PRIVATE sixel-screen::sixel-screen-static)
add_test(NAME negotiation COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/pty_peer.py
    $<TARGET_FILE:test_session> $<TARGET_FILE:test_session_matrix>)
set_tests_properties(negotiation PROPERTIES TIMEOUT 30)
add_executable(test_tty_lifecycle tty_lifecycle.c)
target_link_libraries(test_tty_lifecycle PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_tty_lifecycle PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME tty_lifecycle COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tty_lifecycle.py $<TARGET_FILE:test_tty_lifecycle>)
set_tests_properties(tty_lifecycle PROPERTIES TIMEOUT 30)
add_executable(test_input_events input_events.c)
target_link_libraries(test_input_events PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_input_events PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_executable(test_input_events_matrix input_events.c
    ${PROJECT_SOURCE_DIR}/src/session.c ${PROJECT_SOURCE_DIR}/src/input.c)
target_include_directories(test_input_events_matrix PRIVATE
    ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
target_compile_features(test_input_events_matrix PRIVATE c_std_99)
target_compile_definitions(test_input_events_matrix PRIVATE SS_TEST_CAPABILITIES=1)
target_link_libraries(test_input_events_matrix PRIVATE sixel-screen::sixel-screen-static)
add_test(NAME input_events COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/input_events.py
    $<TARGET_FILE:test_input_events> $<TARGET_FILE:test_input_events_matrix>)
set_tests_properties(input_events PROPERTIES TIMEOUT 30)
find_program(PKG_CONFIG_EXECUTABLE pkg-config)
find_program(READELF_EXECUTABLE readelf)
find_program(NM_EXECUTABLE nm)
pkg_get_variable(LIBSIXEL_PC_DIR libsixel pcfiledir)
pkg_get_variable(LIBSIXEL_LIB_DIR libsixel libdir)
if(NOT PKG_CONFIG_EXECUTABLE OR NOT READELF_EXECUTABLE OR NOT NM_EXECUTABLE)
    message(FATAL_ERROR "install_consumer requires pkg-config, readelf and nm")
endif()
add_test(NAME install_consumer COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/install_consumer.py
    --build ${PROJECT_BINARY_DIR}
    --cmake ${CMAKE_COMMAND}
    --compiler ${CMAKE_C_COMPILER}
    --launcher "${CMAKE_C_COMPILER_LAUNCHER}"
    --pkg-config ${PKG_CONFIG_EXECUTABLE}
    --readelf ${READELF_EXECUTABLE}
    --nm ${NM_EXECUTABLE}
    --libdir ${CMAKE_INSTALL_LIBDIR}
    --version ${PROJECT_VERSION}
    --dependency-pcdir ${LIBSIXEL_PC_DIR}
    --dependency-libdir ${LIBSIXEL_LIB_DIR})
add_test(NAME launch_matrix COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/launch_matrix.py
    --build ${PROJECT_BINARY_DIR}
    --source ${PROJECT_SOURCE_DIR}/examples/framebuffer.c
    --cmake ${CMAKE_COMMAND}
    --compiler ${CMAKE_C_COMPILER}
    --launcher "${CMAKE_C_COMPILER_LAUNCHER}"
    --pkg-config ${PKG_CONFIG_EXECUTABLE}
    --readelf ${READELF_EXECUTABLE}
    --libdir ${CMAKE_INSTALL_LIBDIR}
    --dependency-pcdir ${LIBSIXEL_PC_DIR}
    --dependency-libdir ${LIBSIXEL_LIB_DIR})
set_tests_properties(launch_matrix PROPERTIES TIMEOUT 30)
add_test(NAME docs_consumer COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/docs_consumer.py
    --build ${PROJECT_BINARY_DIR}
    --source ${PROJECT_SOURCE_DIR}/examples/framebuffer.c
    --cmake ${CMAKE_COMMAND}
    --compiler ${CMAKE_C_COMPILER}
    --launcher "${CMAKE_C_COMPILER_LAUNCHER}"
    --pkg-config ${PKG_CONFIG_EXECUTABLE}
    --readelf ${READELF_EXECUTABLE}
    --libdir ${CMAKE_INSTALL_LIBDIR}
    --dependency-pcdir ${LIBSIXEL_PC_DIR}
    --dependency-libdir ${LIBSIXEL_LIB_DIR})
set_tests_properties(docs_consumer PROPERTIES TIMEOUT 60)

# Optional interoperability fixtures compile the independent receiver from an
# explicit read-only checkout. The shipped library has no receiver dependency.
set(SIXEL_SCREEN_RECEIVER_SOURCE "" CACHE PATH "sixel-desktop source for independent receiver tests")
if(SIXEL_SCREEN_RECEIVER_SOURCE)
    add_executable(test_receiver_present receiver_present.c)
    target_link_libraries(test_receiver_present PRIVATE sixel-screen::sixel-screen)
    add_executable(test_receiver_vt receiver_vt.c
        ${SIXEL_SCREEN_RECEIVER_SOURCE}/src/vt/vt.c
        ${SIXEL_SCREEN_RECEIVER_SOURCE}/src/sixel/sixel.c
        ${SIXEL_SCREEN_RECEIVER_SOURCE}/src/sixel/palette.c)
    target_include_directories(test_receiver_vt PRIVATE ${SIXEL_SCREEN_RECEIVER_SOURCE}/src)
    target_link_libraries(test_receiver_vt PRIVATE ZLIB::ZLIB)
    add_test(NAME receiver_replay COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/receiver_replay.py
        $<TARGET_FILE:test_receiver_present> $<TARGET_FILE:test_receiver_vt>
        ${PROJECT_BINARY_DIR}/receiver-evidence)
    set_tests_properties(receiver_replay PROPERTIES TIMEOUT 30)
else()
    add_test(NAME receiver_replay COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/receiver_replay.py --unavailable)
    set_tests_properties(receiver_replay PROPERTIES SKIP_RETURN_CODE 77)
endif()
