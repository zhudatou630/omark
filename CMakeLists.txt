cmake_minimum_required(VERSION 3.21)
project(omark LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(md4c REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Concurrent Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omark_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omark_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omark_core STATIC ${omark_sources})
target_include_directories(omark_core PUBLIC src)
target_link_libraries(omark_core PUBLIC
  md4c::md4c Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(omark_core PUBLIC -Wall -Wextra)

add_executable(omark src/main.cpp src/resources.qrc)
target_link_libraries(omark PRIVATE omark_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(omark_tests tests/omark_tests.cpp src/resources.qrc)
target_link_libraries(omark_tests PRIVATE omark_core Qt6::Test)
add_test(NAME omark_tests COMMAND omark_tests)
set_tests_properties(omark_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

foreach(test file_tests map_tests edit_tests library_tests watch_tests)
  add_executable(${test} tests/${test}.cpp)
  target_link_libraries(${test} PRIVATE omark_core Qt6::Test)
  add_test(NAME ${test} COMMAND ${test})
  set_tests_properties(${test} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endforeach()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omark RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omark.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omark.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(DIRECTORY build/renderers/ DESTINATION ${CMAKE_INSTALL_LIBDIR}/omark USE_SOURCE_PERMISSIONS OPTIONAL)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omark)
