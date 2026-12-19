# SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.24)
project(plasma-bigscreen-software-center VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(ECM 6.14 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
include(ECMAddTests)

find_package(Qt6 REQUIRED COMPONENTS Core Concurrent Gui Network Quick QuickTest Test)
find_package(ZLIB REQUIRED)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(FLATPAK IMPORTED_TARGET flatpak)
endif()
find_path(ZCK_INCLUDE_DIR zck.h)
find_library(ZCK_LIBRARY zck)
if(ZCK_INCLUDE_DIR AND ZCK_LIBRARY)
    set(SC_HAVE_ZCK ON)
    message(STATUS "zchunk found: .zck rpm-md metadata support enabled")
endif()
# zstd: always required — libdnf5/dnf5 ≥ 5.2 cache primary.xml as .xml.zst
find_package(PkgConfig REQUIRED)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
find_package(AppStreamQt 1.1 REQUIRED)
find_package(packagekitqt6 1.1 REQUIRED)

set(CMAKE_AUTOMOC_MACRO_NAMES "Q_OBJECT" "Q_GADGET")

# ---------------------------------------------------------------- application
set(APP_QML_FILES
        src/qml/Main.qml
        src/qml/AppShell.qml
        src/qml/NavigationRail.qml
        src/qml/components/AppCard.qml
        src/qml/components/AppGridView.qml
        src/qml/components/CardRow.qml
        src/qml/components/FeaturedBanner.qml
        src/qml/components/ListRow.qml
        src/qml/components/SectionHeader.qml
        src/qml/components/SectionListView.qml
        src/qml/components/SectionState.qml
        src/qml/components/SortBar.qml
        src/qml/components/ShellDialog.qml
        src/qml/pages/HomePage.qml
        src/qml/pages/CategoriesPage.qml
        src/qml/pages/AppDetailPage.qml
        src/qml/pages/DiscoverPage.qml
        src/qml/pages/UpdatesPage.qml
        src/qml/pages/InstalledPage.qml
        src/qml/pages/SourcesPage.qml
        src/qml/pages/SettingsPage.qml
        src/qml/pages/PageBase.qml
)

add_executable(softwarecenter
    src/main.cpp
    src/ui/uisettings.cpp
    src/ui/uisettings.h
    src/catalog/packagereader.cpp
    src/catalog/packagekitreader.cpp
    src/catalog/rpmmcachereader.cpp
    src/appicons.cpp
    src/appicons.h
    src/catalogmodel.cpp
    src/catalogmodel.h
    src/catalog/appstreampool.cpp
    src/catalog/appstreampool.h
    src/catalog/assembler.cpp
    src/catalog/assembler.h
    src/catalog/catalogstore.cpp
    src/catalog/catalogstore.h
    src/catalog/catalogtypes.h
    src/catalog/packageresolver.cpp
    src/catalog/packageresolver.h
    src/catalog/catalogtypes.cpp
    src/sourcemodel.cpp
    src/sourcemodel.h
    src/transactions/pkclient.cpp
    src/transactions/pkclient.h
    src/transactions/flatpakbridge.cpp
    src/transactions/flatpakbridge.h
    src/transactions/transactionstore.cpp
    src/transactions/transactionstore.h
    src/reviews/odrsclient.cpp
    src/reviews/odrsclient.h
    src/featured/featuredmodel.cpp
    src/featured/featuredmodel.h
    src/recommendations/odrsrankmodel.cpp
    src/recommendations/odrsrankmodel.h
)
qt6_add_resources(softwarecenter "qml"
    PREFIX "/"
    FILES ${APP_QML_FILES}
)

target_include_directories(softwarecenter PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(softwarecenter PRIVATE
    Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::Quick Qt6::DBus Qt6::Network
    AppStreamQt PkgConfig::FLATPAK ZLIB::ZLIB PkgConfig::ZSTD
    PK::packagekitqt6
)
if(SC_HAVE_ZCK)
    target_compile_definitions(softwarecenter PRIVATE SC_HAVE_ZCK)
    target_include_directories(softwarecenter PRIVATE ${ZCK_INCLUDE_DIR})
    target_link_libraries(softwarecenter PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
endif()

# ------------------------------------------------------------------ unit tests
enable_testing()

# ---------------------------------------------------------- transactions test
add_executable(tst_transactions tests/tst_transactions.cpp
    src/transactions/pkclient.cpp src/transactions/flatpakbridge.cpp src/transactions/transactionstore.cpp
    src/catalog/packagekitreader.cpp)
target_include_directories(tst_transactions PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_transactions PRIVATE Qt6::Test Qt6::Core Qt6::DBus
    PK::packagekitqt6 PkgConfig::FLATPAK)
add_test(NAME transactions COMMAND tst_transactions)

add_executable(tst_edgecases tests/tst_edgecases.cpp
    src/catalogmodel.cpp src/sourcemodel.cpp
    src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
    src/catalog/assembler.cpp src/catalog/appstreampool.cpp
    src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp
    src/catalog/packageresolver.cpp src/catalog/rpmmcachereader.cpp)
target_compile_definitions(tst_edgecases PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_edgecases PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_edgecases PRIVATE Qt6::Test Qt6::Core Qt6::Concurrent
    Qt6::Gui Qt6::DBus AppStreamQt PK::packagekitqt6 PkgConfig::FLATPAK ZLIB::ZLIB)
if(SC_HAVE_ZCK)
    target_compile_definitions(tst_edgecases PRIVATE SC_HAVE_ZCK)
    target_include_directories(tst_edgecases PRIVATE ${ZCK_INCLUDE_DIR})
    target_link_libraries(tst_edgecases PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
endif()
add_test(NAME edgecases COMMAND tst_edgecases)

add_executable(tst_catalog tests/tst_catalog.cpp
    src/catalogmodel.cpp src/sourcemodel.cpp src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
    src/catalog/packagereader.cpp src/catalog/rpmmcachereader.cpp)
target_compile_definitions(tst_catalog PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_catalog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_catalog PRIVATE Qt6::Test Qt6::Core Qt6::Gui
    Qt6::Concurrent Qt6::DBus PkgConfig::FLATPAK ZLIB::ZLIB)
if(SC_HAVE_ZCK)
    target_compile_definitions(tst_catalog PRIVATE SC_HAVE_ZCK)
    target_include_directories(tst_catalog PRIVATE ${ZCK_INCLUDE_DIR})
    target_link_libraries(tst_catalog PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
endif()
add_test(NAME catalog COMMAND tst_catalog)

# M1 task 1: store unit tests (change records, stable keys, multiplicity)
add_executable(tst_store tests/tst_store.cpp
    src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp)
target_include_directories(tst_store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_store PRIVATE Qt6::Test Qt6::Core)
add_test(NAME store COMMAND tst_store)

# M1.1: source enable/disable model layer (injectable backend, no real
# repositories touched)
add_executable(tst_sourcetoggle tests/tst_sourcetoggle.cpp src/sourcemodel.cpp
    src/catalog/packagereader.cpp src/catalog/rpmmcachereader.cpp)
target_compile_definitions(tst_sourcetoggle PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_sourcetoggle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_sourcetoggle PRIVATE Qt6::Test Qt6::Core Qt6::Concurrent
    Qt6::DBus PkgConfig::FLATPAK ZLIB::ZLIB PkgConfig::ZSTD)
add_test(NAME sourcetoggle COMMAND tst_sourcetoggle)

# M1 task 4: resolver matrix (unit, gating) + assembler (host)
add_executable(tst_resolver tests/tst_resolver.cpp
    src/catalog/packageresolver.cpp src/catalog/catalogtypes.cpp)
target_include_directories(tst_resolver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_resolver PRIVATE Qt6::Test Qt6::Core)
add_test(NAME resolver COMMAND tst_resolver)

# M1 task 5: rpm-md cache reader (gating; synthetic cache, no host state)
add_executable(tst_rpmmcachereader tests/tst_rpmmcachereader.cpp
    src/catalog/rpmmcachereader.cpp)
set_target_properties(tst_rpmmcachereader PROPERTIES AUTOMOC TRUE)
target_include_directories(tst_rpmmcachereader PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_rpmmcachereader PRIVATE Qt6::Test Qt6::Core ZLIB::ZLIB PkgConfig::ZSTD)
if(SC_HAVE_ZCK)
    target_compile_definitions(tst_rpmmcachereader PRIVATE SC_HAVE_ZCK)
    target_include_directories(tst_rpmmcachereader PRIVATE ${ZCK_INCLUDE_DIR})
    target_link_libraries(tst_rpmmcachereader PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
endif()
add_test(NAME rpmmcachereader COMMAND tst_rpmmcachereader)

# M2 task 2: identity icon provider (resolution order, fallback, snapshot)
add_executable(tst_appicons tests/tst_appicons.cpp src/appicons.cpp
    src/catalog/catalogtypes.cpp)
target_include_directories(tst_appicons PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_appicons PRIVATE Qt6::Test Qt6::Gui Qt6::Quick)
add_test(NAME appicons COMMAND tst_appicons)

add_executable(tst_assembler_host tests/tst_assembler_host.cpp
    src/catalog/appstreampool.cpp src/catalog/assembler.cpp
    src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp src/catalog/packageresolver.cpp
    src/catalog/rpmmcachereader.cpp
    src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp)
target_include_directories(tst_assembler_host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_assembler_host PRIVATE Qt6::Test Qt6::Concurrent AppStreamQt
    PK::packagekitqt6 PkgConfig::FLATPAK ZLIB::ZLIB)
if(SC_HAVE_ZCK)
    target_compile_definitions(tst_assembler_host PRIVATE SC_HAVE_ZCK)
    target_include_directories(tst_assembler_host PRIVATE ${ZCK_INCLUDE_DIR})
    target_link_libraries(tst_assembler_host PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
endif()
add_test(NAME assembler_host COMMAND tst_assembler_host)
set_tests_properties(assembler_host PROPERTIES LABELS "host" TIMEOUT "300")

# M1 task 3: read-only package state reader. Host integration tests carry
# the `host` label and are excluded from the standard gate: ctest -LE host.
# Compiled when the Flatpak development package is present.
if(FLATPAK_FOUND)
    add_executable(tst_packagereader_host tests/tst_packagereader_host.cpp
        src/catalog/packagereader.cpp src/catalog/appstreampool.cpp)
    target_include_directories(tst_packagereader_host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_sources(tst_packagereader_host PRIVATE src/catalog/packagekitreader.cpp)
    target_link_libraries(tst_packagereader_host PRIVATE Qt6::Test AppStreamQt
        PK::packagekitqt6 PkgConfig::FLATPAK)
    add_test(NAME packagereader_host COMMAND tst_packagereader_host)
    set_tests_properties(packagereader_host PROPERTIES LABELS "host")
endif()

# QML-driven tests (navigation + layout). They load the shell from qrc, so
# they link the same resources as the app.
foreach(TEST_INTEGRATION navigation layout refresh)
    add_executable(tst_${TEST_INTEGRATION} tests/tst_${TEST_INTEGRATION}.cpp
        src/appicons.cpp src/ui/uisettings.cpp
        src/transactions/pkclient.cpp src/transactions/flatpakbridge.cpp
        src/transactions/transactionstore.cpp
        src/catalogmodel.cpp src/sourcemodel.cpp
        src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
        src/catalog/assembler.cpp src/catalog/appstreampool.cpp
        src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp src/catalog/packageresolver.cpp
        src/catalog/rpmmcachereader.cpp)
    target_compile_definitions(tst_${TEST_INTEGRATION} PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
    target_include_directories(tst_${TEST_INTEGRATION} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tst_${TEST_INTEGRATION} PRIVATE Qt6::Test Qt6::Quick
        Qt6::Concurrent Qt6::DBus AppStreamQt PK::packagekitqt6 PkgConfig::FLATPAK ZLIB::ZLIB)
    if(SC_HAVE_ZCK)
        target_compile_definitions(tst_${TEST_INTEGRATION} PRIVATE SC_HAVE_ZCK)
        target_include_directories(tst_${TEST_INTEGRATION} PRIVATE ${ZCK_INCLUDE_DIR})
        target_link_libraries(tst_${TEST_INTEGRATION} PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
    endif()
    qt6_add_resources(tst_${TEST_INTEGRATION} "qml"
        PREFIX "/"
        FILES ${APP_QML_FILES})
    add_test(NAME ${TEST_INTEGRATION} COMMAND tst_${TEST_INTEGRATION})
endforeach()

install(FILES data/org.kde.plasma.bigscreen.softwarecenter.desktop
    DESTINATION ${KDE_INSTALL_APPDIR})

# M1.1: privileged helper + polkit action. Package installs (rpm/deb) run
# as root, so these land during normal installation — no user action and
# no extra password prompt. When NOT installed, the app falls back to
# direct pkexec dnf5/flatpak paths that prompt every time.
install(PROGRAMS data/polkit/softwarecenter-priv
    DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
install(FILES data/polkit/org.kde.bigscreen.softwarecenter.policy
    DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)

# --------------------------------------------------------------- reviews test
add_executable(tst_odrs tests/tst_odrs.cpp
    src/reviews/odrsclient.cpp)
target_compile_definitions(tst_odrs PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_odrs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_odrs PRIVATE Qt6::Test Qt6::Core Qt6::Network)
add_test(NAME odrs COMMAND tst_odrs)

add_executable(tst_uisettings tests/tst_uisettings.cpp src/ui/uisettings.cpp)

add_executable(tst_featured tests/tst_featured.cpp src/featured/featuredmodel.cpp)
target_compile_definitions(tst_featured PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_featured PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_featured PRIVATE Qt6::Test Qt6::Core Qt6::Network)
add_test(NAME featured COMMAND tst_featured)
target_include_directories(tst_uisettings PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_uisettings PRIVATE Qt6::Test Qt6::Core)
add_test(NAME uisettings COMMAND tst_uisettings)

# ------------------------------------------------------------ screenshot tool
add_executable(sctake-screenshot tools/screenshot/main.cpp
    src/catalogmodel.cpp src/sourcemodel.cpp src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
    src/catalog/assembler.cpp src/catalog/appstreampool.cpp
    src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp
    src/catalog/packageresolver.cpp src/catalog/rpmmcachereader.cpp src/ui/uisettings.cpp src/appicons.cpp
    src/transactions/pkclient.cpp src/transactions/flatpakbridge.cpp
    src/transactions/transactionstore.cpp src/reviews/odrsclient.cpp
    src/featured/featuredmodel.cpp src/recommendations/odrsrankmodel.cpp)
target_compile_definitions(sctake-screenshot PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(sctake-screenshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(sctake-screenshot PROPERTIES AUTOMOC ON)
target_link_libraries(sctake-screenshot PRIVATE Qt6::Quick Qt6::Concurrent Qt6::DBus
    AppStreamQt PkgConfig::FLATPAK ZLIB::ZLIB PK::packagekitqt6)
if(SC_HAVE_ZCK)
    target_compile_definitions(sctake-screenshot PRIVATE SC_HAVE_ZCK)
    target_include_directories(sctake-screenshot PRIVATE ${ZCK_INCLUDE_DIR})
    target_link_libraries(sctake-screenshot PRIVATE ${ZCK_LIBRARY} PkgConfig::ZSTD)
endif()
qt6_add_resources(sctake-screenshot "qml"
    PREFIX "/"
    FILES ${APP_QML_FILES})
