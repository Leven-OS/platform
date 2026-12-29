# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Programs outside the Store: AppImage, .deb, Windows programs
add_library(debplan STATIC debplan.cpp debplan.h)
target_include_directories(debplan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(debplan PUBLIC Qt6::Core)

add_library(programs STATIC appimage.cpp appimage.h deb.cpp deb.h installed.cpp installed.h programs.cpp programs.h windows.cpp windows.h launcher.h flatpakref.h)
target_include_directories(programs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(programs PRIVATE DEB_ADMIN="${DEB_ADMIN}")
target_link_libraries(programs PUBLIC debplan Qt6::Core KF6::Service KF6::KIOCore KF6::KIOGui KF6::ConfigCore KF6::CoreAddons)

# apt simulation is separate: it also runs as root, so no KDE dependencies
add_subdirectory(windows)
add_subdirectory(list)
add_subdirectory(deb)
