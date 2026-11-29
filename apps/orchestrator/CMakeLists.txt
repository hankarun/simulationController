# simorchestrator: central service (plan section 3.2). Serves the controller web app.
#   core/  logic: agent API + registry, session plan/runner, discovery, web app -> simorchestrator_core (testable)
#   src/   entry point + tray icon                            -> simorchestrator
# --headless runs without a tray icon (Windows service / Linux daemon).

add_library(simorchestrator_core STATIC
    core/orchestrator_service.cpp
    core/orchestrator_service.h
    core/session_plan.cpp
    core/session_plan.h
    core/session_manager.cpp
    core/session_manager.h
    core/session_runner.cpp
    core/session_runner.h
    core/web_assets.h
    ${CMAKE_CURRENT_BINARY_DIR}/web_assets.cpp)
target_include_directories(simorchestrator_core PUBLIC core)

# Controller web app: web/* plus Bootstrap, embedded into the binary (works without internet).
set(WEB_FILES
    "index.html=${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
    "assets/app.js=${CMAKE_CURRENT_SOURCE_DIR}/web/app.js"
    "assets/app.css=${CMAKE_CURRENT_SOURCE_DIR}/web/app.css"
    "assets/bootstrap.min.css=${bootstrap_SOURCE_DIR}/dist/css/bootstrap.min.css"
    "assets/bootstrap.bundle.min.js=${bootstrap_SOURCE_DIR}/dist/js/bootstrap.bundle.min.js"
    "assets/bootstrap-icons.min.css=${bootstrap_icons_SOURCE_DIR}/font/bootstrap-icons.min.css"
    "assets/fonts/bootstrap-icons.woff2=${bootstrap_icons_SOURCE_DIR}/font/fonts/bootstrap-icons.woff2")
set(WEB_SOURCES "")
foreach(f IN LISTS WEB_FILES)
    string(REGEX REPLACE "^[^=]*=" "" src "${f}")
    list(APPEND WEB_SOURCES "${src}")
endforeach()
list(JOIN WEB_FILES "|" WEB_FILES_ARG)  # ";" would split the command line
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/web_assets.cpp
    COMMAND ${CMAKE_COMMAND} "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/web_assets.cpp" -DNAMESPACE=simorch::web
            "-DFILES=${WEB_FILES_ARG}" -P ${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake
    DEPENDS ${WEB_SOURCES} ${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake
    COMMENT "Embedding controller web app"
    VERBATIM)
target_link_libraries(simorchestrator_core
    PUBLIC  SimControl::simcore
    PRIVATE httplib::httplib)

add_executable(simorchestrator src/main.cpp)
target_link_libraries(simorchestrator PRIVATE simorchestrator_core SimControl::simtray CLI11::CLI11)
set_target_properties(simorchestrator PROPERTIES WIN32_EXECUTABLE ON)
target_link_options(simorchestrator PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/ENTRY:mainCRTStartup>)
install(TARGETS simorchestrator RUNTIME DESTINATION bin COMPONENT orchestrator)
