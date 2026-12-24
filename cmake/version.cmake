# FenOsa · 2026-12-23 · GPL-3.0
#
# The version comes from -DINPUT_VERSION=… or from the environment variable of the same name, for example 1.5.0 or v1.5.0-beta.2.
# Without them it is the one in version.txt, which the Android version reads too.
if (NOT DEFINED INPUT_VERSION)
    set(INPUT_VERSION "$ENV{INPUT_VERSION}")
endif ()
if ("${INPUT_VERSION}" STREQUAL "")
    file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/version.txt" INPUT_VERSION LIMIT_COUNT 1)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/version.txt")
endif ()
set(FENOSA_VERSION "${INPUT_VERSION}")

# Windows and macOS want bare numbers: what a version has before its suffix, four of them, with zeros for the missing ones.
set(numbers 1.0)
foreach (form "([0-9]+(\\.[0-9]+)+)" "^[vV]?([0-9]+(\\.[0-9]+)*)(-.*)?$")
    if (FENOSA_VERSION MATCHES "${form}")
        set(numbers "${CMAKE_MATCH_1}")
    endif ()
endforeach ()
string(REPLACE "." ";" numbers "${numbers}.0.0.0")
list(GET numbers 0 FENOSA_VERSION_MAJOR)
list(GET numbers 1 FENOSA_VERSION_MINOR)
list(GET numbers 2 FENOSA_VERSION_PATCH)
list(GET numbers 3 FENOSA_VERSION_REVISION)
unset(numbers)
message(STATUS "FenOsa '${FENOSA_VERSION}': ${FENOSA_VERSION_MAJOR}.${FENOSA_VERSION_MINOR}.${FENOSA_VERSION_PATCH}.${FENOSA_VERSION_REVISION}")

configure_file("${CMAKE_CURRENT_LIST_DIR}/FenOsaVersion.h.in" "${CMAKE_BINARY_DIR}/FenOsaVersion.h" @ONLY)
