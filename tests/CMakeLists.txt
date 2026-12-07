add_executable(test_version version.c)
target_link_libraries(test_version PRIVATE sixel-screen::sixel-screen)
target_compile_definitions(test_version PRIVATE
    EXPECTED_VERSION="${PROJECT_VERSION}")
add_test(NAME version COMMAND test_version)

add_executable(test_frame_contract frame_contract.c)
target_link_libraries(test_frame_contract PRIVATE sixel-screen::sixel-screen-static)
target_include_directories(test_frame_contract PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME frame_contract COMMAND test_frame_contract)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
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
