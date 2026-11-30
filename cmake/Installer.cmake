# Install components and the Windows installer (NSIS) with selectable modules.
#
#   Component     Contents
#   agent         bin/simclient.exe (+ Qt runtime), configs/agent.toml
#   orchestrator  bin/simorchestrator.exe (+ Qt runtime), configs/orchestrator.toml, base/, systems/
#   tools         bin/simrelease.exe
#   docs          docs/simcontrol-docs.pdf (if built with scripts/docs-pdf.sh)
#   webdocs       docs/html/ static documentation pages (if built with mkdocs build)
#   runtime       MSVC runtime DLLs (Windows; always installed)
#
# Windows:  cmake --build --preset windows-installer
#           -> build/windows-msvc/SimControl-<version>-setup.exe   (needs NSIS 3: makensis)

set(SIMCONTROL_DOCS_PDF "${PROJECT_SOURCE_DIR}/build/simcontrol-docs.pdf" CACHE FILEPATH
    "PDF manual for the docs component (scripts/docs-pdf.sh); skipped if missing")

# Configuration examples. The installer puts them in ProgramData and never overwrites existing ones.
install(FILES configs/agent.toml DESTINATION configs COMPONENT agent)
install(FILES configs/orchestrator.toml DESTINATION configs COMPONENT orchestrator)
install(DIRECTORY configs/base DESTINATION configs COMPONENT orchestrator)
install(DIRECTORY configs/systems DESTINATION configs COMPONENT orchestrator
        PATTERN "dev.toml" EXCLUDE)   # development only (fake_sim_app)
install(FILES "${SIMCONTROL_DOCS_PDF}" DESTINATION docs COMPONENT docs OPTIONAL)

# The same documentation as static web pages (mkdocs build); the webdocs module of the installer.
set(SIMCONTROL_DOCS_SITE "${PROJECT_SOURCE_DIR}/build/site" CACHE PATH
    "Built documentation site (mkdocs build); skipped if missing")
if(EXISTS "${SIMCONTROL_DOCS_SITE}/index.html")
    install(DIRECTORY "${SIMCONTROL_DOCS_SITE}/" DESTINATION docs/html COMPONENT webdocs)
endif()

if(NOT WIN32)
    return()
endif()

# MSVC runtime next to the executables (app-local), so no VC++ redistributable is needed.
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT runtime)
include(InstallRequiredSystemLibraries)

# Qt DLLs and plugins (windeployqt) for the two programs with a tray icon. Runs after the
# executable is installed (CMP0082: install rules run in declaration order).
if(SIMCONTROL_QT_MAJOR EQUAL 6)
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
    qt_generate_deploy_app_script(TARGET simclient OUTPUT_SCRIPT simclient_deploy
                                  NO_TRANSLATIONS NO_COMPILER_RUNTIME)
    install(SCRIPT "${simclient_deploy}" COMPONENT agent)
    qt_generate_deploy_app_script(TARGET simorchestrator OUTPUT_SCRIPT simorchestrator_deploy
                                  NO_TRANSLATIONS NO_COMPILER_RUNTIME)
    install(SCRIPT "${simorchestrator_deploy}" COMPONENT orchestrator)
else()
    # Qt 5 has no deploy-script API: run windeployqt on the installed executable.
    find_package(Qt5 REQUIRED COMPONENTS Widgets)
    get_target_property(_qmake Qt5::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin "${_qmake}" DIRECTORY)
    find_program(SIMCONTROL_WINDEPLOYQT windeployqt HINTS "${_qt_bin}" NO_DEFAULT_PATH REQUIRED)
    foreach(pair "simclient;agent" "simorchestrator;orchestrator")
        list(GET pair 0 exe)
        list(GET pair 1 component)
        install(CODE "
            execute_process(
                COMMAND \"${SIMCONTROL_WINDEPLOYQT}\" --no-translations --no-compiler-runtime
                        --no-system-d3d-compiler --no-opengl-sw
                        \"\${CMAKE_INSTALL_PREFIX}/bin/${exe}.exe\"
                RESULT_VARIABLE rc)
            if(rc)
                message(FATAL_ERROR \"windeployqt failed for ${exe}.exe\")
            endif()"
            COMPONENT ${component})
    endforeach()
endif()

find_program(SIMCONTROL_MAKENSIS makensis
             PATHS "C:/Program Files (x86)/NSIS" "C:/Program Files/NSIS"
             DOC "NSIS compiler for the installer target")

add_custom_target(installer
    COMMAND "${CMAKE_COMMAND}"
            "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
            "-DCONFIG=$<CONFIG>"
            "-DVERSION=${PROJECT_VERSION}"
            "-DMAKENSIS=${SIMCONTROL_MAKENSIS}"
            "-DNSI=${PROJECT_SOURCE_DIR}/installer/windows/simcontrol.nsi"
            "-DOUT=${CMAKE_BINARY_DIR}/SimControl-${PROJECT_VERSION}-setup.exe"
            -P "${PROJECT_SOURCE_DIR}/cmake/BuildInstaller.cmake"
    DEPENDS simclient simorchestrator simrelease
    USES_TERMINAL
    VERBATIM
    COMMENT "Building the Windows installer")
