# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
add_library(services STATIC src/bus.cpp src/bus.h src/tree.cpp src/tree.h src/drives.cpp src/drives.h src/beside.h src/camera.cpp src/camera.h src/alarms.cpp src/alarms.h src/sharing.cpp src/sharing.h src/power-modes.cpp src/power-modes.h src/backlight.cpp src/backlight.h src/compressed-memory.cpp src/compressed-memory.h)
target_include_directories(services PUBLIC src)
target_link_libraries(services PUBLIC Qt6::Core Qt6::Gui Qt6::DBus KF6::Service)
target_compile_definitions(services PRIVATE MEMORY_ADMIN="${MEMORY_ADMIN}")
add_subdirectory(memory)
translate(services services)
