# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Common build setup. PROJECT_ID is defined only here; must not end with .desktop
set(PROJECT_ID "org.levenos")

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# For programs that run outside Leven OS, on Windows or in Flatpak: only Qt, no KDE and no D-Bus
option(PORTABLE "Build without KDE Frameworks" OFF)
if(PORTABLE)
    include(GNUInstallDirs)
    set(KDE_INSTALL_DATADIR ${CMAKE_INSTALL_DATADIR})
    find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Widgets Qml Quick LinguistTools)
else()
    find_package(ECM REQUIRED NO_MODULE)
    list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
    # Otherwise plugin paths are looked up as for Qt 5
    set(QT_MAJOR_VERSION 6)
    include(KDEInstallDirs)
    include(KDECompilerSettings NO_POLICY_SCOPE)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Widgets Qml Quick DBus Test LinguistTools)
    find_package(KF6 6.10 REQUIRED COMPONENTS WindowSystem Service KIO CoreAddons GuiAddons GlobalAccel Config I18n JobWidgets Holidays)
endif()
qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 NEW)
add_compile_definitions(PROJECT_ID="${PROJECT_ID}")

function(translate goal name)
    qt_add_lrelease(TS_FILES translations/${name}_cs.ts QM_FILES_OUTPUT_VARIABLE qm)
    set_source_files_properties(${qm} PROPERTIES QT_RESOURCE_ALIAS ${name}_cs.qm)
    qt_add_resources(${goal} translations_${name} PREFIX /translations BASE ${CMAKE_CURRENT_BINARY_DIR} FILES ${qm})
endfunction()

set(DEB_ADMIN ${KDE_INSTALL_FULL_LIBEXECDIR}/leven-deb-administrator)
set(MEMORY_ADMIN ${KDE_INSTALL_FULL_LIBEXECDIR}/leven-memory-administrator)
set(PHONE_PROTECTION ${KDE_INSTALL_FULL_LIBEXECDIR}/leven-phone-protection)

include(${CMAKE_CURRENT_LIST_DIR}/Rust.cmake)
