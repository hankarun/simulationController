# simclient: agent on every PC (plan section 3.1). Tray icon + local status page.
#   core/  logic: discovery, control connection, process control, status page -> simclient_core (testable)
#   src/   entry point + tray icon                             -> simclient

add_library(simclient_core STATIC
    core/client_service.cpp
    core/client_service.h
    core/status_page.cpp
    core/status_page.h
    core/power.cpp
    core/power.h
    core/child_process.h
    core/process_manager.cpp
    core/process_manager.h
    core/sysinfo.cpp
    core/sysinfo.h
    $<IF:$<BOOL:${WIN32}>,core/process_win.cpp,core/process_posix.cpp>)
target_include_directories(simclient_core PUBLIC core)
target_link_libraries(simclient_core
    PUBLIC  SimControl::simcore
    PRIVATE httplib::httplib)

add_executable(simclient src/main.cpp)
target_link_libraries(simclient PRIVATE simclient_core SimControl::simtray CLI11::CLI11)
# Tray app: no console window on Windows (logs go to the log file and the status page).
set_target_properties(simclient PROPERTIES WIN32_EXECUTABLE ON)
target_link_options(simclient PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/ENTRY:mainCRTStartup>)
install(TARGETS simclient RUNTIME DESTINATION bin COMPONENT agent)
