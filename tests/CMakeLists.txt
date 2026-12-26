# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Fake system services, tests only
add_subdirectory(standIns-serviceSet)
add_executable(trial-translations translations.cpp)
target_link_libraries(trial-translations PRIVATE services language programList Qt6::Test)
add_test(NAME translations COMMAND trial-translations)
