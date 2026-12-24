set(PLATFORM_SOURCES 3rdparty/WinCommander.cpp src/sys/windows/guihelper.cpp src/sys/windows/MiniDump.cpp src/sys/windows/eventHandler.cpp src/sys/windows/AutoRun.cpp src/sys/windows/UrlScheme.cpp src/sys/windows/SystemProxy.cpp src/sys/windows/CoreElevation.cpp src/sys/windows/Hardening.cpp
        src/sys/windows/Account.cpp src/sys/windows/Trust.cpp src/sys/windows/TaskScheduler.cpp src/sys/windows/WerDumps.cpp src/sys/windows/CoreGrant.cpp
        src/sys/windows/Shortcut.cpp)
set(PLATFORM_LIBRARIES wininet wsock32 ws2_32 user32 rasapi32 iphlpapi ntdll wbemuuid psapi shell32 advapi32)
# Headless glue that includes <windows.h>; appended after ENGINE_SOURCES so no portable TU follows it in an MSVC unity batch.
set(PLATFORM_HEADLESS_SOURCES src/sys/windows/ServiceManager_win.cpp src/sys/windows/HostPresence_win.cpp
        src/sys/windows/StopRequests.cpp src/sys/windows/ServiceFolder.cpp src/sys/windows/PipePeers.cpp)

include(cmake/windows/generate_product_version.cmake)
generate_product_version(
        WINDOWS_VERSION_RC
        ICON "${CMAKE_SOURCE_DIR}/res/FenOsa.ico"
        NAME "Feno"
        BUNDLE "Feno"
        COMPANY_NAME "Feno"
        COMPANY_COPYRIGHT "Throne and Feno contributors"
        FILE_DESCRIPTION "Feno"
        ORIGINAL_FILENAME "Feno.exe"
        VERSION_MAJOR ${FENOSA_VERSION_MAJOR}
        VERSION_MINOR ${FENOSA_VERSION_MINOR}
        VERSION_PATCH ${FENOSA_VERSION_PATCH}
        VERSION_REVISION ${FENOSA_VERSION_REVISION}
)
if (MINGW)
    # windres hands -I to the preprocessor unquoted, so a project path with a space breaks it. The version resource
    # finds its own header next to itself and needs no include paths or definitions.
    set(CMAKE_RC_COMPILE_OBJECT "<CMAKE_RC_COMPILER> -O coff <SOURCE> <OBJECT>")
endif ()
add_definitions(-DUNICODE -D_UNICODE -DNOMINMAX)
set(GUI_TYPE WIN32)
if (MSVC)
    add_compile_options("/utf-8")
    add_definitions(-D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -D_SCL_SECURE_NO_WARNINGS -D_CRT_SECURE_NO_WARNINGS)
endif ()
