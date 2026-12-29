# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(leven-memory-administrator main.cpp)
target_link_libraries(leven-memory-administrator PRIVATE Qt6::Core)
install(TARGETS leven-memory-administrator DESTINATION ${KDE_INSTALL_LIBEXECDIR})
configure_file(memory.policy.in ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.memory.policy @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.memory.policy DESTINATION ${KDE_INSTALL_DATADIR}/polkit-1/actions)
