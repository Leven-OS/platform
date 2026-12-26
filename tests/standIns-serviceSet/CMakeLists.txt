# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(standIns main.cpp base.cpp base.h network.cpp firewall.cpp people.cpp bluez.cpp computer.cpp drives.cpp)
target_link_libraries(standIns PRIVATE Qt6::Core Qt6::DBus)
