# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(leven-deb main.cpp)
target_link_libraries(leven-deb PRIVATE programs)
install(TARGETS leven-deb ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

add_executable(leven-deb-administrator administrator.cpp)
target_link_libraries(leven-deb-administrator PRIVATE debplan)
install(TARGETS leven-deb-administrator DESTINATION ${KDE_INSTALL_LIBEXECDIR})
configure_file(deb.policy.in ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.deb.policy @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_ID}.deb.policy DESTINATION ${KDE_INSTALL_DATADIR}/polkit-1/actions)
