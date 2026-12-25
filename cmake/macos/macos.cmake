enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD ${CMAKE_CXX_STANDARD})
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
find_library(SECURITY_FRAMEWORK Security)
find_library(APPKIT_FRAMEWORK AppKit)
# The links of the system (autostart, fenosa://) and the switch between a window and a tray icon.
find_library(COREFOUNDATION_FRAMEWORK CoreFoundation)
find_library(CORESERVICES_FRAMEWORK CoreServices)
find_library(APPLICATIONSERVICES_FRAMEWORK ApplicationServices)
set(PLATFORM_SOURCES include/sys/macos/MacOS.h src/sys/macos/Administrator.cpp src/sys/macos/AutoRun.cpp src/sys/macos/UrlScheme.cpp src/sys/macos/SystemProxy.cpp src/sys/macos/WindowTitle.mm src/sys/macos/ProgramIcon.mm src/sys/macos/Accessibility.mm
        src/sys/unix/HostPresence.cpp)
set(PLATFORM_LIBRARIES ${SECURITY_FRAMEWORK} ${APPKIT_FRAMEWORK} ${COREFOUNDATION_FRAMEWORK} ${CORESERVICES_FRAMEWORK} ${APPLICATIONSERVICES_FRAMEWORK})