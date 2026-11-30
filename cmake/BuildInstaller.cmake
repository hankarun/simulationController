# cmake -P script behind the "installer" target: stages every install component in its own
# folder, then compiles installer/windows/simcontrol.nsi with makensis.
#   -DBUILD_DIR -DCONFIG -DVERSION -DMAKENSIS -DNSI -DOUT

foreach(var BUILD_DIR CONFIG VERSION NSI OUT)
    if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
        message(FATAL_ERROR "BuildInstaller.cmake: -D${var}=... is required")
    endif()
endforeach()
if(NOT MAKENSIS OR MAKENSIS MATCHES "NOTFOUND$")
    message(FATAL_ERROR "makensis not found. Install NSIS 3 (https://nsis.sourceforge.io) "
                        "or set -DSIMCONTROL_MAKENSIS=<path to makensis.exe> and re-configure.")
endif()

set(stage "${BUILD_DIR}/installer-stage")
file(TO_NATIVE_PATH "${stage}" stage_native)   # NSIS wildcards need backslashes
file(REMOVE_RECURSE "${stage}")

foreach(component runtime agent orchestrator tools docs webdocs)
    message(STATUS "Staging ${component}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --config "${CONFIG}"
                --component ${component} --prefix "${stage}/${component}"
        RESULT_VARIABLE rc)
    if(rc)
        message(FATAL_ERROR "staging component '${component}' failed")
    endif()
endforeach()

execute_process(
    COMMAND "${MAKENSIS}" -V3 "-DVERSION=${VERSION}" "-DSTAGE=${stage_native}" "-DOUTFILE=${OUT}" "${NSI}"
    RESULT_VARIABLE rc)
if(rc)
    message(FATAL_ERROR "makensis failed")
endif()
message(STATUS "Installer: ${OUT}")
