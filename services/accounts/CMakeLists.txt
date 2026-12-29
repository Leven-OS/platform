# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Online accounts and their network drives: a small Rust service, D-Bus activated
find_program(CARGO cargo REQUIRED)
set(rust ${CMAKE_BINARY_DIR}/platform/accounts/rust)
# The administrator helper; the policy names this exact path
set(helper ${KDE_INSTALL_FULL_LIBEXECDIR}/leven-zerotier)
set(cargo ${CMAKE_COMMAND} -E env CARGO_TERM_COLOR=never PROJECT_ID=${PROJECT_ID} ZEROTIER_HELPER=${helper} ${CARGO})
set(options --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml --target-dir ${rust} --release --quiet)
file(GLOB sources CONFIGURE_DEPENDS src/*.rs)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/leven-accounts ${CMAKE_BINARY_DIR}/leven-zerotier
    COMMAND ${cargo} build ${options}
    COMMAND ${CMAKE_COMMAND} -E copy ${rust}/release/leven-accounts ${CMAKE_BINARY_DIR}/leven-accounts
    COMMAND ${CMAKE_COMMAND} -E copy ${rust}/release/leven-zerotier ${CMAKE_BINARY_DIR}/leven-zerotier
    DEPENDS ${sources} Cargo.toml Cargo.lock COMMENT "Rust leven-accounts" VERBATIM)
add_custom_target(leven-accounts ALL DEPENDS ${CMAKE_BINARY_DIR}/leven-accounts)
add_test(NAME accounts COMMAND ${cargo} test ${options})
install(PROGRAMS ${CMAKE_BINARY_DIR}/leven-accounts DESTINATION ${KDE_INSTALL_BINDIR})
install(PROGRAMS ${CMAKE_BINARY_DIR}/leven-zerotier DESTINATION ${KDE_INSTALL_LIBEXECDIR})
set(ZEROTIER_HELPER ${helper})
configure_file(zerotier.policy.in ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.zerotier.policy @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.zerotier.policy DESTINATION ${KDE_INSTALL_DATADIR}/polkit-1/actions)

set(ACCOUNTS_BIN ${CMAKE_BINARY_DIR}/leven-accounts)
configure_file(accounts.dbus.in ${CMAKE_BINARY_DIR}/share/dbus-1/services/${PROJECT_ID}.Accounts.service @ONLY)
set(ACCOUNTS_BIN ${KDE_INSTALL_FULL_BINDIR}/leven-accounts)
configure_file(accounts.dbus.in ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.Accounts.service @ONLY)
configure_file(leven-accounts-connect.service.in ${CMAKE_CURRENT_BINARY_DIR}/leven-accounts-connect.service @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.Accounts.service DESTINATION ${KDE_INSTALL_DBUSSERVICEDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/leven-accounts-connect.service DESTINATION ${KDE_INSTALL_SYSTEMDUSERUNITDIR})
