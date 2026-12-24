# Tests of FenOsa's own modules. Each one builds only the sources it checks, so no engine, network or user data is needed.
#   cmake -S tests -B <build folder> -G Ninja -DCMAKE_PREFIX_PATH=<Qt>
#   cmake --build <build folder> && ctest --test-dir <build folder> --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(FenosaTests C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Test Widgets Network)
include(../cmake/macos/QtIncludePath.cmake)
enable_testing()
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)

function(fenosa_test name)
    cmake_parse_arguments(T "" "" "SOURCES;LIBS" ${ARGN})
    list(TRANSFORM T_SOURCES PREPEND ${ROOT}/)
    add_executable(${name} ${name}.cpp ${T_SOURCES})
    target_include_directories(${name} PRIVATE ${ROOT})
    target_link_libraries(${name} PRIVATE Qt6::Test ${T_LIBS})
    target_compile_options(${name} PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

fenosa_test(tst_schedule SOURCES include/schedule/JobClock.h include/schedule/JobScheduler.h src/schedule/JobScheduler.cpp)
fenosa_test(tst_connection SOURCES src/engine/connection/RestartHints.cpp src/engine/supervisor/LastWords.cpp
        src/engine/supervisor/RestartPolicy.cpp)
fenosa_test(tst_channel SOURCES src/api/CoreChannel.cpp LIBS Qt6::Network)
fenosa_test(tst_compat SOURCES include/base/Compatibility.h)
fenosa_test(tst_startup SOURCES include/startup/CommandLine.h src/startup/CommandLine.cpp include/startup/InstanceChannel.h
        src/startup/InstanceChannel.cpp include/startup/Languages.h src/startup/Languages.cpp LIBS Qt6::Network)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/stub/FenOsaVersion.h "#pragma once\n#define FENOSA_VERSION \"test\"\n")
fenosa_test(tst_base SOURCES src/base/Dialogs.cpp src/base/Json.cpp src/base/Log.cpp src/base/LogBuffer.cpp src/base/Net.cpp
        src/base/Text.cpp src/base/Threads.cpp src/base/UserLog.cpp
        src/startup/CommandLine.cpp $<$<BOOL:${WIN32}>:src/sys/windows/guihelper.cpp> LIBS Qt6::Widgets Qt6::Network)
if (WIN32)
    fenosa_test(tst_shortcut SOURCES src/sys/windows/Shortcut.cpp LIBS ole32 uuid)
endif ()
fenosa_test(tst_logger SOURCES include/base/Log.h src/base/Log.cpp src/startup/CommandLine.cpp)
target_include_directories(tst_logger PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
target_include_directories(tst_base PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
fenosa_test(tst_otp SOURCES src/otp/Otp.cpp)
fenosa_test(tst_validation SOURCES src/validation/Values.cpp src/validation/Addresses.cpp src/validation/GoRegex.cpp)
set(BASE src/base/Log.cpp src/base/LogBuffer.cpp src/base/Threads.cpp src/base/UserLog.cpp src/startup/CommandLine.cpp)
fenosa_test(tst_folder SOURCES src/startup/DataFolder.cpp src/startup/FolderClaim.cpp src/startup/FolderLock.cpp
        src/startup/LaunchMode.cpp src/startup/PreviousCopy.cpp ${BASE})
fenosa_test(tst_http SOURCES src/net/Http.cpp ${BASE} LIBS Qt6::Network)
fenosa_test(tst_shared SOURCES src/base/Countries.cpp src/base/Notice.cpp src/device/Device.cpp src/configs/RuleSetMirror.cpp
        src/net/LanAddress.cpp ${BASE} LIBS Qt6::Network)
# With the options of the program's own SQLite, which leave some of it out.
file(STRINGS ${ROOT}/CMakeLists.txt SQLITE_OPTIONS REGEX "^ +SQLITE_[A-Z_0-9]+(=[0-9]+)?$")
list(TRANSFORM SQLITE_OPTIONS STRIP)
file(GLOB SQLITE ${ROOT}/3rdparty/SQLiteCpp/src/*.c*)
add_library(sqlite STATIC ${SQLITE})
target_include_directories(sqlite PRIVATE ${ROOT})
target_compile_definitions(sqlite PUBLIC ${SQLITE_OPTIONS})
fenosa_test(tst_database SOURCES src/database/Database.cpp src/database/DbErrors.cpp src/database/PartialCopy.cpp
        src/base/Notice.cpp ${BASE} LIBS sqlite)
target_include_directories(tst_database PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
fenosa_test(tst_repos SOURCES src/database/Database.cpp src/database/DbErrors.cpp src/database/EntityIds.cpp
        src/database/IpListsRepo.cpp src/database/MarkersRepo.cpp src/database/OtpProfilesRepo.cpp
        src/database/StatsFile.cpp src/database/TrafficStatsRepo.cpp src/database/entities/Group.cpp
        src/database/entities/OtpProfile.cpp src/database/entities/SubscriptionOptions.cpp src/otp/Otp.cpp
        src/base/Notice.cpp ${BASE} LIBS sqlite)
target_include_directories(tst_repos PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
target_include_directories(tst_folder PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
target_include_directories(tst_http PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
target_include_directories(tst_shared PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
fenosa_test(tst_subscriptions SOURCES src/subscription/AppLinks.cpp src/subscription/DocumentText.cpp
        src/subscription/GroupDiff.cpp src/subscription/ImportReport.cpp src/subscription/JobQueue.cpp src/subscription/ServerNotes.cpp
        src/subscription/reading/AmneziaExport.cpp src/subscription/reading/Formats.cpp src/subscription/reading/JsonText.cpp
        src/subscription/reading/YamlMerge.cpp src/database/entities/SubscriptionOptions.cpp src/base/Json.cpp src/base/Text.cpp ${BASE})
target_include_directories(tst_subscriptions PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/stub)
fenosa_test(tst_quit SOURCES include/ui/fenosa/Quit.h src/ui/fenosa/Quit.cpp LIBS Qt6::Widgets)

# The driver for the checks of the whole program in ui/ (see docs/dev/TESTING.md). ctest does not run those: they need a built FenOsa.
add_library(fenosadriver MODULE ui/driver.cpp ui/driver.json)
target_link_libraries(fenosadriver PRIVATE Qt6::Test Qt6::Widgets Qt6::Network)
