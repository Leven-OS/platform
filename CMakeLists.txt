# SPDX-FileCopyrightText: 2026 Project authors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.24)
project(platform VERSION 0.1.0 LANGUAGES C CXX)
if(PROJECT_IS_TOP_LEVEL)
    include(cmake/Base.cmake)
    enable_testing()
endif()

# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Shared libraries and headless services; must not use other parts (nastroje/hranice.mjs)
if(NOT DEFINED PLATFORM_CASTI)
    set(PLATFORM_CASTI services services/devices services/accounts backup calendar language programs math tests)
endif()
foreach(cast ${PLATFORM_CASTI})
    add_subdirectory(${cast})
endforeach()
