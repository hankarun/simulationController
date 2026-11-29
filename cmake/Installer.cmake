# Install components and the Windows installer (NSIS) with selectable modules.
#
#   Component     Contents
#   agent         bin/simclient.exe (+ Qt runtime), configs/agent.toml
#   orchestrator  bin/simorchestrator.exe (+ Qt runtime), configs/orchestrator.toml, base/, systems/
#   tools         bin/simrelease.exe
#   docs          docs/simcontrol-docs.pdf (if built with scripts/docs-pdf.sh)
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

if(NOT WIN32)
    return()
endif()

# MSVC runtime next to the executables (app-local), so no VC++ redistributable is needed.
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT runtime)
include(InstallRequiredSystemLibraries)

# Qt DLLs and plugins (windeployqt) for the two programs with a tray icon. Runs after the
# executable is installed (CMP0082: install rules run in declaration order).
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
qt_generate_deploy_app_script(TARGET simclient OUTPUT_SCRIPT simclient_deploy
                              NO_TRANSLATIONS NO_COMPILER_RUNTIME)
install(SCRIPT "${simclient_deploy}" COMPONENT agent)
qt_generate_deploy_app_script(TARGET simorchestrator OUTPUT_SCRIPT simorchestrator_deploy
                              NO_TRANSLATIONS NO_COMPILER_RUNTIME)
install(SCRIPT "${simorchestrator_deploy}" COMPONENT orchestrator)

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
