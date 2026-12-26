# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Phone connection: a small Rust service, D-Bus activated, see docs/specification/25
find_program(CARGO cargo REQUIRED)
set(rust ${CMAKE_CURRENT_BINARY_DIR}/rust)
file(GLOB sources CONFIGURE_DEPENDS src/*.rs examples/*.rs)
set(cargo ${CMAKE_COMMAND} -E env CARGO_TERM_COLOR=never PROJECT_ID=${PROJECT_ID} ${CARGO})
set(options --release --quiet --locked --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml --target-dir ${rust})
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/leven-devices ${CMAKE_BINARY_DIR}/phone
    COMMAND ${cargo} build ${options} --bins --examples
    COMMAND ${CMAKE_COMMAND} -E copy ${rust}/release/leven-devices ${CMAKE_BINARY_DIR}/leven-devices
    COMMAND ${CMAKE_COMMAND} -E copy ${rust}/release/examples/phone ${CMAKE_BINARY_DIR}/phone
    DEPENDS ${sources} Cargo.toml Cargo.lock COMMENT "Rust leven-devices" VERBATIM)
add_custom_target(leven-devices ALL DEPENDS ${CMAKE_BINARY_DIR}/leven-devices)
add_test(NAME devices COMMAND ${cargo} test ${options})
install(PROGRAMS ${CMAKE_BINARY_DIR}/leven-devices DESTINATION ${KDE_INSTALL_BINDIR})

set(DEVICES_BIN ${CMAKE_BINARY_DIR}/leven-devices)
configure_file(devices.dbus.in ${CMAKE_BINARY_DIR}/share/dbus-1/services/${PROJECT_ID}.Devices.service @ONLY)
set(DEVICES_BIN ${KDE_INSTALL_FULL_BINDIR}/leven-devices)
set(DEVICES_UNIT "SystemdService=leven-devices.service")
configure_file(devices.dbus.in ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.Devices.service @ONLY)
configure_file(leven-devices.service.in ${CMAKE_CURRENT_BINARY_DIR}/leven-devices.service @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.Devices.service DESTINATION ${KDE_INSTALL_DBUSSERVICEDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/leven-devices.service DESTINATION ${KDE_INSTALL_SYSTEMDUSERUNITDIR})

add_executable(leven-phone-protection protection/main.cpp)
target_compile_definitions(leven-phone-protection PRIVATE SERVICE="${KDE_INSTALL_FULL_BINDIR}/leven-devices")
target_link_libraries(leven-phone-protection PRIVATE Qt6::Core Qt6::DBus)
install(TARGETS leven-phone-protection DESTINATION ${KDE_INSTALL_LIBEXECDIR})
configure_file(protection/phone.policy.in ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.phone.policy @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.phone.policy DESTINATION ${KDE_INSTALL_DATADIR}/polkit-1/actions)
