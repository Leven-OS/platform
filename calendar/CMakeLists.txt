# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Calendar events library, used by the Calendar app and the shell overview program
find_package(KF6CalendarCore REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Network)
add_library(events STATIC src/events.cpp src/events.h src/links.cpp src/links.h)
target_include_directories(events PUBLIC src)
target_link_libraries(events PUBLIC Qt6::Core KF6::CalendarCore)
add_library(downloading STATIC src/downloading.cpp src/downloading.h)
target_link_libraries(downloading PUBLIC events Qt6::Network)
add_executable(leven-calendar-download src/download.cpp)
target_link_libraries(leven-calendar-download PRIVATE downloading)
add_executable(leven-calendar-overview src/overview.cpp)
target_link_libraries(leven-calendar-overview PRIVATE events)
install(TARGETS leven-calendar-overview leven-calendar-download ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
add_executable(trial-calendar tests/events.cpp)
target_link_libraries(trial-calendar PRIVATE events Qt6::Test)
add_test(NAME calendar COMMAND trial-calendar)
