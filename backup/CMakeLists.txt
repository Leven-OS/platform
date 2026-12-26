# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Headless backup without Qt, run by the shell, see docs/specification/12-backups.md
find_program(CARGO cargo REQUIRED)
set(rust ${CMAKE_CURRENT_BINARY_DIR}/rust)
set(goal ${CMAKE_BINARY_DIR}/leven-backup)
file(GLOB sources CONFIGURE_DEPENDS core/src/*.rs)
set(cargo ${CMAKE_COMMAND} -E env CARGO_TERM_COLOR=never ${CARGO})
add_custom_command(OUTPUT ${goal}
    COMMAND ${cargo} build --release --quiet --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/core/Cargo.toml --target-dir ${rust}
    COMMAND ${CMAKE_COMMAND} -E copy ${rust}/release/leven-backup ${goal}
    DEPENDS ${sources} core/Cargo.toml COMMENT "Rust leven-backup" VERBATIM)
add_custom_target(leven-backup ALL DEPENDS ${goal})
install(PROGRAMS ${goal} DESTINATION ${KDE_INSTALL_BINDIR})
add_test(NAME backup COMMAND ${cargo} test --release --quiet --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/core/Cargo.toml --target-dir ${rust})
