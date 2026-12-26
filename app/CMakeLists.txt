cmake_minimum_required(VERSION 3.20)

project(AuroraThermalControl VERSION 0.7.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Charts Network)

add_executable(aurora-thermal-control
    src/main.cpp
    src/desktop.cpp
    src/updater.cpp
    src/dashboard.cpp
    src/dashboard.h
    src/fanpanel.cpp
    src/fanpanel.h
)

target_compile_definitions(aurora-thermal-control PRIVATE AURORA_VERSION="${PROJECT_VERSION}")
target_link_libraries(aurora-thermal-control PRIVATE
    Qt6::Widgets
    Qt6::Charts
    Qt6::Network
)
qt_add_resources(aurora-thermal-control "artwork" PREFIX "/" FILES resources/alien-head.png resources/aurora-r6.png resources/aurora.png resources/neon.qss)

option(AURORA_UI_TESTS "Build isolated dashboard smoke test" OFF)
if(AURORA_UI_TESTS)
    enable_testing()
    add_executable(updater-test ../tests/updater.cpp src/updater.cpp)
    target_link_libraries(updater-test PRIVATE Qt6::Widgets Qt6::Network)
    add_test(NAME updater COMMAND updater-test)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(desktop-test ../tests/desktop.cpp src/desktop.cpp)
    target_link_libraries(desktop-test PRIVATE Qt6::Widgets Qt6::Test)
    add_test(NAME desktop COMMAND desktop-test -platform offscreen --autostart)
    add_executable(dashboard-test ../tests/dashboard.cpp src/dashboard.cpp src/fanpanel.cpp)
    target_compile_definitions(dashboard-test PRIVATE AURORA_TEST_DASHBOARD)
    target_link_libraries(dashboard-test PRIVATE Qt6::Widgets Qt6::Network Qt6::Test)
    add_test(NAME dashboard COMMAND dashboard-test -platform offscreen)
    set_tests_properties(dashboard PROPERTIES TIMEOUT 30)
endif()
install(TARGETS aurora-thermal-control RUNTIME DESTINATION bin)
install(FILES resources/remade-for-linux.desktop DESTINATION share/applications)
install(FILES resources/alien-head.png DESTINATION share/icons/hicolor/512x512/apps
        RENAME aurora-r6-command-center.png)

if(AURORA_UI_TESTS)
    # Explicit opt-in executable, deliberately not a CTest target.
    add_executable(live-presets EXCLUDE_FROM_ALL ../tests/live_presets.cpp src/dashboard.cpp src/fanpanel.cpp)
    target_link_libraries(live-presets PRIVATE Qt6::Widgets Qt6::Network Qt6::Test)
endif()
