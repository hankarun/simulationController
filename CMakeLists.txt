cmake_minimum_required(VERSION 3.25)

project(SimControl
    VERSION 0.1.0
    DESCRIPTION "Distributed simulation orchestration system"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SIMCONTROL_BUILD_TESTS "Build unit tests" ON)

# The controller is a web app served by the orchestrator. Client and orchestrator show a
# tray/taskbar icon through libs/simtray, the only place Qt is used (linked privately).

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(Dependencies)

add_subdirectory(libs/simcore)
add_subdirectory(libs/simtray)
add_subdirectory(apps/client)
add_subdirectory(apps/orchestrator)
add_subdirectory(apps/simrelease)

include(Installer)   # install components (agent, orchestrator, tools, docs) + Windows NSIS installer

if(SIMCONTROL_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
