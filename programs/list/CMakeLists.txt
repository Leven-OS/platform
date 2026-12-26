# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Is a program installed, openable, in the store? "@." prefix = our own app
qt_add_library(programList STATIC)
qt_add_qml_module(programList URI ProgramList VERSION 1.0 RESOURCE_PREFIX / QML_FILES ProgramsFromWindows.qml RESOURCES installers.js)
target_link_libraries(programList PUBLIC Qt6::Qml)
translate(programList programs)
