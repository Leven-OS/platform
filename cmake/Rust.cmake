# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
find_program(CARGO cargo REQUIRED)

# Rust app core as library leven-<name>-core; a second call does nothing
function(rust_core name sourceRef)
    set(crate leven-${name}-core)
    if(TARGET ${crate})
        return()
    endif()
    set(rust ${CMAKE_BINARY_DIR}/apps/${name}/rust)
    string(REPLACE "-" "_" file ${crate})
    set(library ${rust}/release/lib${file}.a)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${sourceRef}/src/*.rs)
    add_custom_command(OUTPUT ${library} ${rust}/cxxbridge/${crate}/src/lib.rs.h
        COMMAND ${CMAKE_COMMAND} -E env CARGO_TERM_COLOR=never ${CARGO} build --release --quiet --manifest-path ${sourceRef}/Cargo.toml --target-dir ${rust}
        COMMAND ${CMAKE_COMMAND} -E touch ${library}
        DEPENDS ${sources} ${sourceRef}/Cargo.toml ${sourceRef}/build.rs COMMENT "Rust ${crate}" VERBATIM)
    add_custom_target(leven-${name}-rust DEPENDS ${library})
    # IMPORTED STATIC, not INTERFACE: app libraries must link after the core
    file(MAKE_DIRECTORY ${rust}/cxxbridge)
    add_library(${crate} STATIC IMPORTED GLOBAL)
    set_target_properties(${crate} PROPERTIES IMPORTED_LOCATION ${library} INTERFACE_INCLUDE_DIRECTORIES ${rust}/cxxbridge)
    add_dependencies(${crate} leven-${name}-rust)
    add_test(NAME ${name}-core COMMAND ${CMAKE_COMMAND} -E env CARGO_TERM_COLOR=never ${CARGO} test --release --quiet --manifest-path ${sourceRef}/Cargo.toml --target-dir ${rust})
endfunction()
