# simtray: tray / taskbar notification icon with a context menu.
# Implemented with Qt (QSystemTrayIcon). Qt is linked PRIVATE and used nowhere else:
# the rest of the code base only sees the plain C++ interface in simtray/tray.h.
# Works with Qt 6 or Qt 5.15 (whichever CMAKE_PREFIX_PATH / QTDIR points to; Qt 6 preferred).
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
if(QT_VERSION VERSION_LESS 5.15)
    message(FATAL_ERROR "simtray needs Qt 5.15 or Qt 6 (found ${QT_VERSION})")
endif()
set(SIMCONTROL_QT_MAJOR ${QT_VERSION_MAJOR} CACHE INTERNAL "Qt major version used by simtray")

add_library(simtray STATIC
    include/simtray/tray.h
    src/tray_qt.cpp)
add_library(SimControl::simtray ALIAS simtray)
target_include_directories(simtray PUBLIC include)
target_link_libraries(simtray PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)
