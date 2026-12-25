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
find_package(KF6NewStuffCore 6.9 REQUIRED)
find_package(KF6NewStuff 6.9 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FLATPAK REQUIRED IMPORTED_TARGET flatpak)
# Discover backend parity: snapd-qt (snap transactions) + libfwupd (firmware)
find_package(Snapd REQUIRED)
pkg_check_modules(FWUPD REQUIRED IMPORTED_TARGET fwupd)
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
        src/qml/pages/NewStuffPage.qml
        src/knewstuff/knewstuffconfigmodel.h
        src/qml/pages/PageBase.qml
)

add_executable(softwarecenter
    src/main.cpp
    src/ui/uisettings.cpp
    src/ui/uisettings.h
    src/catalog/packagereader.cpp
    src/catalog/packagekitreader.cpp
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
    src/catalog/snapreader.cpp
    src/catalog/snapreader.h
    src/catalog/snapstoremodel.cpp
    src/catalog/snapstoremodel.h
    src/catalog/snapiconfetcher.cpp
    src/catalog/snapiconfetcher.h
    src/knewstuff/knewstuffconfigmodel.cpp
    src/knewstuff/knewstuffconfigmodel.h
    src/catalog/catalogtypes.cpp
    src/sourcemodel.cpp
    src/sourcemodel.h
    src/transactions/pkclient.cpp
    src/transactions/pkclient.h
    src/transactions/flatpakbridge.cpp
    src/transactions/flatpakbridge.h
    src/transactions/snapbridge.cpp
    src/transactions/snapbridge.h
    src/transactions/fwupdbridge.cpp
    src/transactions/fwupdbridge.h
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
    AppStreamQt PkgConfig::FLATPAK PK::packagekitqt6 Snapd::Core PkgConfig::FWUPD
    KF6::NewStuffCore Qt6::Qml Qt6::Quick
)

# ------------------------------------------------------------------ unit tests
enable_testing()

# ---------------------------------------------------------- transactions test
add_executable(tst_transactions tests/tst_transactions.cpp
    src/transactions/pkclient.cpp src/transactions/pkclient.h
    src/transactions/flatpakbridge.cpp src/transactions/flatpakbridge.h
    src/transactions/snapbridge.cpp src/transactions/snapbridge.h
    src/transactions/fwupdbridge.cpp src/transactions/fwupdbridge.h
    src/transactions/transactionstore.cpp src/catalog/packagekitreader.cpp)
target_include_directories(tst_transactions PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_transactions PRIVATE Qt6::Test Qt6::Core Qt6::DBus Qt6::Network
    PK::packagekitqt6 PkgConfig::FLATPAK Snapd::Core PkgConfig::FWUPD)
add_test(NAME transactions COMMAND tst_transactions)

add_executable(tst_edgecases tests/tst_edgecases.cpp
    src/catalogmodel.cpp src/sourcemodel.cpp
    src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
    src/catalog/assembler.cpp src/catalog/appstreampool.cpp
    src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp
    src/catalog/packageresolver.cpp src/catalog/snapreader.cpp
    src/catalog/snapstoremodel.cpp)
target_compile_definitions(tst_edgecases PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_edgecases PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_edgecases PRIVATE Qt6::Test Qt6::Core Qt6::Concurrent
    Qt6::Gui Qt6::DBus Qt6::Network AppStreamQt PK::packagekitqt6 PkgConfig::FLATPAK Snapd::Core)
add_test(NAME edgecases COMMAND tst_edgecases)

add_executable(tst_catalog tests/tst_catalog.cpp
    src/catalogmodel.cpp src/sourcemodel.cpp src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
    src/catalog/packagereader.cpp)
target_compile_definitions(tst_catalog PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_catalog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_catalog PRIVATE Qt6::Test Qt6::Core Qt6::Gui
    Qt6::Concurrent Qt6::DBus PkgConfig::FLATPAK PK::packagekitqt6)
add_test(NAME catalog COMMAND tst_catalog)

# M1 task 1: store unit tests (change records, stable keys, multiplicity)
add_executable(tst_store tests/tst_store.cpp
    src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp)
target_include_directories(tst_store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_store PRIVATE Qt6::Test Qt6::Core)
add_test(NAME store COMMAND tst_store)

# Snap icon fetcher: offline local-file/cache behavior (network downloads
# stay on the real host session, not in the gate)
add_executable(tst_snapiconfetcher tests/tst_snapiconfetcher.cpp
    src/catalog/snapiconfetcher.cpp src/catalog/catalogstore.cpp
    src/catalog/catalogtypes.cpp)
target_include_directories(tst_snapiconfetcher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_snapiconfetcher PRIVATE Qt6::Test Qt6::Core Qt6::Gui Qt6::Network)
add_test(NAME snapiconfetcher COMMAND tst_snapiconfetcher)

# M1.1: source enable/disable model layer (injectable backend, no real
# repositories touched)
add_executable(tst_sourcetoggle tests/tst_sourcetoggle.cpp src/sourcemodel.cpp
    src/catalog/packagereader.cpp)
target_compile_definitions(tst_sourcetoggle PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(tst_sourcetoggle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_sourcetoggle PRIVATE Qt6::Test Qt6::Core Qt6::Concurrent
    Qt6::DBus PkgConfig::FLATPAK PK::packagekitqt6)
add_test(NAME sourcetoggle COMMAND tst_sourcetoggle)

# M1 task 4: resolver matrix (unit, gating) + assembler (host)
add_executable(tst_resolver tests/tst_resolver.cpp
    src/catalog/packageresolver.cpp src/catalog/catalogtypes.cpp)
target_include_directories(tst_resolver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_resolver PRIVATE Qt6::Test Qt6::Core)
add_test(NAME resolver COMMAND tst_resolver)

# M2 task 2: identity icon provider (resolution order, fallback, snapshot)
add_executable(tst_appicons tests/tst_appicons.cpp src/appicons.cpp
    src/catalog/catalogtypes.cpp)
target_include_directories(tst_appicons PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_appicons PRIVATE Qt6::Test Qt6::Gui Qt6::Quick)
add_test(NAME appicons COMMAND tst_appicons)

add_executable(tst_assembler_host tests/tst_assembler_host.cpp
    src/catalog/appstreampool.cpp src/catalog/assembler.cpp
    src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp src/catalog/packageresolver.cpp
    src/catalog/snapreader.cpp src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp)
target_include_directories(tst_assembler_host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(tst_assembler_host PRIVATE Qt6::Test Qt6::Concurrent Qt6::Network AppStreamQt
    PK::packagekitqt6 PkgConfig::FLATPAK Snapd::Core)
add_test(NAME assembler_host COMMAND tst_assembler_host)
set_tests_properties(assembler_host PROPERTIES LABELS "host" TIMEOUT "900")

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
    set_tests_properties(packagereader_host PROPERTIES LABELS "host" TIMEOUT "900")
endif()

# QML-driven tests (navigation + layout). They load the shell from qrc, so
# they link the same resources as the app.
foreach(TEST_INTEGRATION navigation layout refresh)
    add_executable(tst_${TEST_INTEGRATION} tests/tst_${TEST_INTEGRATION}.cpp
        src/appicons.cpp src/ui/uisettings.cpp
        src/transactions/pkclient.cpp src/transactions/flatpakbridge.cpp
        src/transactions/snapbridge.cpp src/transactions/fwupdbridge.cpp
        src/catalog/snapstoremodel.cpp
        src/knewstuff/knewstuffconfigmodel.cpp src/knewstuff/knewstuffconfigmodel.h
        src/transactions/transactionstore.cpp
        src/catalogmodel.cpp src/sourcemodel.cpp
        src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
        src/catalog/assembler.cpp src/catalog/appstreampool.cpp
        src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp
        src/catalog/packageresolver.cpp src/catalog/snapreader.cpp)
    target_compile_definitions(tst_${TEST_INTEGRATION} PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
    target_include_directories(tst_${TEST_INTEGRATION} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tst_${TEST_INTEGRATION} PRIVATE Qt6::Test Qt6::Quick Qt6::Qml
        Qt6::Concurrent Qt6::DBus Qt6::Network AppStreamQt PK::packagekitqt6
        PkgConfig::FLATPAK Snapd::Core PkgConfig::FWUPD KF6::NewStuffCore)
    qt6_add_resources(tst_${TEST_INTEGRATION} "qml"
        PREFIX "/"
        FILES ${APP_QML_FILES})
    add_test(NAME ${TEST_INTEGRATION} COMMAND tst_${TEST_INTEGRATION})
endforeach()

install(TARGETS softwarecenter
    RUNTIME DESTINATION ${KDE_INSTALL_BINDIR})
set(BIGSCREEN_ARTWORK_URI "file://${CMAKE_INSTALL_PREFIX}/${KDE_INSTALL_DATADIR}/plasma-bigscreen-software-center/artwork/artwork.json")
configure_file(
    data/org.kde.plasma.bigscreen.softwarecenter.desktop
    ${CMAKE_CURRENT_BINARY_DIR}/org.kde.plasma.bigscreen.softwarecenter.desktop
    @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/org.kde.plasma.bigscreen.softwarecenter.desktop
    DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES
    data/artwork/artwork.json
    data/artwork/bigscreen-discover-hero.png
    data/artwork/bigscreen-discover-logo.png
    data/artwork/bigscreen-discover-grid-landscape.png
    data/artwork/bigscreen-discover-grid-portrait.png
    DESTINATION ${KDE_INSTALL_DATADIR}/plasma-bigscreen-software-center/artwork)
install(FILES data/icons/scalable/apps/bigscreen-discover.svg
    DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
foreach(icon_size 16 22 32 48 64 128 256 2048)
    install(FILES data/icons/${icon_size}x${icon_size}/apps/bigscreen-discover.png
        DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/${icon_size}x${icon_size}/apps)
endforeach()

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

add_executable(tst_knewstuffconfigmodel tests/tst_knewstuffconfigmodel.cpp
    src/knewstuff/knewstuffconfigmodel.cpp src/knewstuff/knewstuffconfigmodel.h)
target_link_libraries(tst_knewstuffconfigmodel PRIVATE Qt6::Test Qt6::Core)
add_test(NAME knewstuffconfigmodel COMMAND tst_knewstuffconfigmodel)

# ------------------------------------------------------------ screenshot tool
add_executable(sctake-screenshot tools/screenshot/main.cpp
    src/catalogmodel.cpp src/sourcemodel.cpp src/catalog/catalogstore.cpp src/catalog/catalogtypes.cpp
    src/catalog/assembler.cpp src/catalog/appstreampool.cpp
    src/catalog/packagereader.cpp src/catalog/packagekitreader.cpp
    src/catalog/packageresolver.cpp src/catalog/snapreader.cpp
    src/catalog/snapstoremodel.cpp
    src/ui/uisettings.cpp src/appicons.cpp
    src/transactions/pkclient.cpp src/transactions/flatpakbridge.cpp
    src/transactions/snapbridge.cpp src/transactions/fwupdbridge.cpp
    src/transactions/transactionstore.cpp src/reviews/odrsclient.cpp
    src/featured/featuredmodel.cpp src/recommendations/odrsrankmodel.cpp)
target_compile_definitions(sctake-screenshot PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS)
target_include_directories(sctake-screenshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(sctake-screenshot PROPERTIES AUTOMOC ON)
target_link_libraries(sctake-screenshot PRIVATE Qt6::Quick Qt6::Concurrent Qt6::DBus
    Qt6::Network AppStreamQt PkgConfig::FLATPAK PK::packagekitqt6 Snapd::Core
    PkgConfig::FWUPD)
qt6_add_resources(sctake-screenshot "qml"
    PREFIX "/"
    FILES ${APP_QML_FILES})
