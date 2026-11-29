# simtray: tray / taskbar notification icon with a context menu.
# Implemented with Qt (QSystemTrayIcon). Qt is linked PRIVATE and used nowhere else:
# the rest of the code base only sees the plain C++ interface in simtray/tray.h.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

add_library(simtray STATIC
    include/simtray/tray.h
    src/tray_qt.cpp)
add_library(SimControl::simtray ALIAS simtray)
target_include_directories(simtray PUBLIC include)
target_link_libraries(simtray PRIVATE Qt6::Widgets)
