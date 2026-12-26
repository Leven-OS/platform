# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(leven-windows main.cpp)
target_link_libraries(leven-windows PRIVATE programs)
install(TARGETS leven-windows ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

set(reader ${CMAKE_BINARY_DIR}/leven-exe-details)
file(GLOB sources CONFIGURE_DEPENDS reader/src/*.rs)
add_custom_command(OUTPUT ${reader}
    COMMAND ${CMAKE_COMMAND} -E env CARGO_TERM_COLOR=never ${CARGO} build --release --locked --quiet --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/reader/Cargo.toml --target-dir ${CMAKE_CURRENT_BINARY_DIR}/rust
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/rust/release/leven-exe-details ${reader}
    DEPENDS ${sources} reader/Cargo.toml reader/Cargo.lock COMMENT "Rust leven-exe-details" VERBATIM)
add_custom_target(exe-details ALL DEPENDS ${reader})
install(PROGRAMS ${reader} DESTINATION ${KDE_INSTALL_BINDIR})
