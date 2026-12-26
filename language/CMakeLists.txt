# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Czech city names for time zones
find_package(ICU REQUIRED COMPONENTS uc i18n)
add_library(language STATIC keyboard.cpp keyboard.h time.cpp time.h)
target_include_directories(language PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(language PUBLIC services Qt6::Core Qt6::DBus PRIVATE KF6::ConfigCore KF6::I18nLocaleData ICU::i18n ICU::uc)
translate(language language)
