cmake_minimum_required(VERSION 3.20)

project(FenOsa VERSION 0.1)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "/Zi" "/Z7" CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
endif()

#### Dead code stripping ####
# link.exe disables /OPT:REF and /OPT:ICF whenever /DEBUG is passed.
if (MSVC)
    add_link_options(
            $<$<NOT:$<CONFIG:Debug>>:/INCREMENTAL:NO>
            $<$<NOT:$<CONFIG:Debug>>:/OPT:REF>
            $<$<NOT:$<CONFIG:Debug>>:/OPT:ICF>
    )
else ()
    add_compile_options(-ffunction-sections -fdata-sections)
    # Turns a buffer overflow into a crash instead of a way in.
    add_compile_options(-fstack-protector-strong $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-U_FORTIFY_SOURCE> $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-D_FORTIFY_SOURCE=2>)
    if (APPLE)
        add_link_options(-Wl,-dead_strip)
    else ()
        add_link_options(-Wl,--gc-sections)
    endif ()
endif ()

if (UNIX AND NOT APPLE)
    set(QT_DBUS_COMPONENT DBus)
    set(QT_DBUS_LIBRARY Qt6::DBus)
endif ()

find_package(Qt6 REQUIRED COMPONENTS Widgets Network LinguistTools ${QT_DBUS_COMPONENT})
include(cmake/macos/QtIncludePath.cmake)

include("cmake/version.cmake")

#### Platform Variables ####
if (APPLE)
    include("cmake/macos/macos.cmake")
elseif (WIN32)
    include("cmake/windows/windows.cmake")
else ()
    include("cmake/linux/linux.cmake")
endif ()

#### For Dumps ####
if (NOT MSVC)
    add_compile_options(-fno-omit-frame-pointer)
endif()

# Qt drops file/line from QMessageLogContext in non-debug builds without this.
add_compile_definitions(QT_MESSAGELOGCONTEXT)

#### default prefix path ####

message("[CMAKE_PREFIX_PATH] ${CMAKE_PREFIX_PATH}")

# for some cross toolchain
list(APPEND CMAKE_FIND_ROOT_PATH ${CMAKE_PREFIX_PATH})
message("[CMAKE_FIND_ROOT_PATH] ${CMAKE_FIND_ROOT_PATH}")

# Must precede every add_subdirectory/add_library below.
set(BUILD_SHARED_LIBS OFF)

find_package(Threads)

add_compile_definitions($<$<CONFIG:Debug>:FENOSA_DEBUG>)

# Distro packaging hooks: a core reached through a PATH wrapper, and prefixes the app cannot chmod itself.
if (FENOSA_CORE_IN_PATH)
    add_compile_definitions(FENOSA_CORE_IN_PATH)
endif ()
if (FENOSA_ELEVATION_HINT)
    add_compile_definitions(FENOSA_ELEVATION_HINT="${FENOSA_ELEVATION_HINT}")
endif ()
if (FENOSA_DESKTOP_EXEC)
    add_compile_definitions(FENOSA_DESKTOP_EXEC="${FENOSA_DESKTOP_EXEC}")
endif ()

include("cmake/myproto.cmake")

# Sources
set(PROJECT_SOURCES
        ${PLATFORM_SOURCES}

        src/main.cpp
        include/base/App.h
        include/base/Base.h
        include/base/Countries.h
        src/base/Countries.cpp
        include/base/Dialogs.h
        src/base/Dialogs.cpp
        include/base/Json.h
        src/base/Json.cpp
        include/base/Log.h
        src/base/Log.cpp
        include/base/LogBuffer.h
        src/base/LogBuffer.cpp
        include/base/Net.h
        src/base/Net.cpp
        include/base/Notice.h
        src/base/Notice.cpp
        include/base/Sink.h
        include/base/Text.h
        src/base/Text.cpp
        include/base/Threads.h
        src/base/Threads.cpp
        include/base/UserLog.h
        src/base/UserLog.cpp
        include/otp/Otp.h
        src/otp/Otp.cpp
        include/validation/Validation.h
        include/validation/ValidationText.h
        src/validation/Common.h
        src/validation/Addresses.cpp
        src/validation/GoRegex.cpp
        src/validation/Values.cpp
        include/schedule/JobClock.h
        include/schedule/JobScheduler.h
        src/schedule/JobScheduler.cpp
        include/startup/CommandLine.h
        src/startup/CommandLine.cpp
        include/startup/DataFolder.h
        src/startup/DataFolder.cpp
        include/startup/Desktop.h
        src/startup/Desktop.cpp
        include/startup/FolderClaim.h
        src/startup/FolderClaim.cpp
        include/startup/FolderLock.h
        src/startup/FolderLock.cpp
        include/startup/InstanceChannel.h
        src/startup/InstanceChannel.cpp
        include/startup/Languages.h
        src/startup/Languages.cpp
        include/startup/LaunchMode.h
        src/startup/LaunchMode.cpp
        include/startup/OpenFolder.h
        src/startup/OpenFolder.cpp
        include/startup/PreviousCopy.h
        src/startup/PreviousCopy.cpp
        include/startup/Removal.h
        src/startup/Removal.cpp
        include/startup/StopSignals.h
        src/startup/StopSignals.cpp
        include/sys/ProcessName.hpp
        src/sys/ProcessName.cpp
        include/net/Http.h
        src/net/Http.cpp
        src/net/HttpPolicy.cpp
        include/net/LocalNetwork.h
        src/net/LanAddress.cpp
        src/net/LocalNetwork.cpp
        include/device/Device.h
        src/device/Device.cpp
        include/session/Core.h
        src/session/Core.cpp
        include/session/Credentials.h
        src/session/Credentials.cpp
        include/session/Running.h
        src/session/Running.cpp

        3rdparty/QrDecoder.cpp

        3rdparty/quirc/decode.c
        3rdparty/quirc/identify.c
        3rdparty/quirc/quirc.c
        3rdparty/quirc/version_db.c

        3rdparty/monocypher/monocypher.c
        3rdparty/monocypher/monocypher.h

        3rdparty/SQLiteCpp/src/Backup.cpp
        3rdparty/SQLiteCpp/src/Column.cpp
        3rdparty/SQLiteCpp/src/Database.cpp
        3rdparty/SQLiteCpp/src/Exception.cpp
        3rdparty/SQLiteCpp/src/Savepoint.cpp
        3rdparty/SQLiteCpp/src/sqlite3.c
        3rdparty/SQLiteCpp/src/Statement.cpp
        3rdparty/SQLiteCpp/src/Transaction.cpp

        src/api/RPC.cpp
        include/api/CoreChannel.h
        src/api/CoreChannel.cpp
        include/api/remote/Connection.hpp
        include/api/remote/Listener.hpp
        include/api/remote/Message.hpp
        include/api/remote/Overlay.hpp
        include/api/remote/PeerGuard.hpp
        include/api/remote/Postbox.hpp
        include/api/remote/Protocol.hpp
        include/api/remote/Router.hpp
        include/api/remote/RouterAnswers.hpp
        include/api/remote/RouterBackupParts.hpp
        include/api/remote/RouterConnector.hpp
        include/api/remote/RouterDesk.hpp
        include/api/remote/RouterEndpoints.hpp
        include/api/remote/RouterFeeds.hpp
        include/api/remote/RouterOutcomes.hpp
        include/api/remote/RouterPending.hpp
        include/api/remote/RouterReaders.hpp
        include/api/remote/RouterTestJobs.hpp
        include/api/remote/RouterTransfers.hpp
        include/api/remote/RouterViews.hpp
        include/api/remote/SecureChannel.hpp
        include/api/remote/Server.hpp
        src/api/remote/Connection.cpp
        src/api/remote/KeyFile.cpp
        src/api/remote/Listener.cpp
        src/api/remote/ListenerSettings.cpp
        src/api/remote/Message.cpp
        src/api/remote/PeerGuard.cpp
        src/api/remote/Postbox.cpp
        src/api/remote/Protocol.cpp
        src/api/remote/Router.cpp
        src/api/remote/RouterAnswers.cpp
        src/api/remote/RouterBackups.cpp
        src/api/remote/RouterConnection.cpp
        src/api/remote/RouterConnections.cpp
        src/api/remote/RouterConnector.cpp
        src/api/remote/RouterEndpoints.cpp
        src/api/remote/RouterFeeds.cpp
        src/api/remote/RouterGroups.cpp
        src/api/remote/RouterListings.cpp
        src/api/remote/RouterModes.cpp
        src/api/remote/RouterOutcomes.cpp
        src/api/remote/RouterPending.cpp
        src/api/remote/RouterProfiles.cpp
        src/api/remote/RouterProgram.cpp
        src/api/remote/RouterReaders.cpp
        src/api/remote/RouterRestores.cpp
        src/api/remote/RouterRoutes.cpp
        src/api/remote/RouterStats.cpp
        src/api/remote/RouterTestJobs.cpp
        src/api/remote/RouterTests.cpp
        src/api/remote/RouterTransfers.cpp
        src/api/remote/RouterViews.cpp
        src/api/remote/RouterWarp.cpp
        src/api/remote/SecureChannel.cpp
        src/api/remote/Server.cpp

        src/stats/traffic/TrafficLooper.cpp
        include/stats/StatsSink.hpp
        include/stats/traffic/TrafficStatsManager.hpp
        src/stats/traffic/TrafficStatsManager.cpp

        include/subscription/AppLinks.h
        src/subscription/AppLinks.cpp
        include/subscription/AutoUpdate.h
        src/subscription/AutoUpdate.cpp
        include/subscription/DocumentImport.h
        src/subscription/DocumentImport.cpp
        include/subscription/DocumentReader.h
        src/subscription/DocumentReader.cpp
        include/subscription/DocumentText.h
        src/subscription/DocumentText.cpp
        include/subscription/Download.h
        src/subscription/Download.cpp
        include/subscription/GroupCleanup.h
        src/subscription/GroupCleanup.cpp
        include/subscription/GroupDiff.h
        src/subscription/GroupDiff.cpp
        include/subscription/GroupRefresh.h
        src/subscription/GroupRefresh.cpp
        include/subscription/GroupUpdater.h
        src/subscription/GroupUpdater.cpp
        include/subscription/ImportFilter.h
        src/subscription/ImportFilter.cpp
        include/subscription/ImportReport.h
        src/subscription/ImportReport.cpp
        src/subscription/ImportReportBox.cpp
        include/subscription/JobQueue.h
        src/subscription/JobQueue.cpp
        include/subscription/Outcome.h
        src/subscription/Outcome.cpp
        include/subscription/ParseReport.h
        include/subscription/ProviderRouting.h
        src/subscription/ProviderRouting.cpp
        include/subscription/ServerIntake.h
        src/subscription/ServerIntake.cpp
        include/subscription/ServerNotes.h
        src/subscription/ServerNotes.cpp
        include/subscription/ServerTwins.h
        src/subscription/ServerTwins.cpp
        include/subscription/reading/AmneziaExport.h
        include/subscription/reading/Collector.h
        include/subscription/reading/Formats.h
        include/subscription/reading/Importers.h
        include/subscription/reading/JsonText.h
        include/subscription/reading/Labels.h
        include/subscription/reading/XrayVless.h
        include/subscription/reading/YamlMerge.h
        src/subscription/reading/AmneziaExport.cpp
        src/subscription/reading/ClashImport.cpp
        src/subscription/reading/Collector.cpp
        src/subscription/reading/ConfigFiles.cpp
        src/subscription/reading/Formats.cpp
        src/subscription/reading/JsonText.cpp
        src/subscription/reading/Labels.cpp
        src/subscription/reading/LinkImport.cpp
        src/subscription/reading/SingBoxImport.cpp
        src/subscription/reading/XrayImport.cpp
        src/subscription/reading/XrayVless.cpp
        src/subscription/reading/YamlMerge.cpp

        include/configs/ParseDiagnostics.h
        src/configs/ParseDiagnostics.cpp
        include/configs/ProcessRules.h
        src/configs/ProcessRules.cpp
        include/configs/clash/Entry.h
        src/configs/clash/Reader.cpp
        include/configs/clash/Reader.h
        src/configs/clash/Scalars.cpp
        include/configs/clash/Scalars.h
        src/configs/clash/TlsWrappers.cpp
        src/configs/clash/Values.cpp
        include/configs/clash/Values.h
        src/configs/files/AnyConnectXml.cpp
        src/configs/files/OpenConnectFile.cpp
        src/configs/files/OpenVpnFile.cpp
        src/configs/files/VpnFileParts.cpp
        include/configs/files/VpnFileParts.h
        include/configs/files/VpnFiles.h
        src/routing/EmbeddedRouting.cpp
        include/routing/EmbeddedRouting.h
        src/routing/GroupRoute.cpp
        include/routing/GroupRoute.h
        src/routing/HappRoute.cpp
        include/routing/HappRoute.h
        src/routing/ProvidedRoute.cpp
        include/routing/ProvidedRoute.h
        src/routing/RemoteRoutes.cpp
        include/routing/RemoteRoutes.h
        src/routing/ServerRules.cpp
        include/routing/ServerRules.h
        src/routing/ServerVariants.cpp
        include/routing/ServerVariants.h
        src/routing/SourceRules.cpp
        include/routing/SourceRules.h

        include/sys/ChildGroup.h
        src/sys/ChildGroup.cpp

        include/sys/KillSwitch.hpp
        src/sys/KillSwitch.cpp
        include/sys/KillSwitchGuard.h
        src/sys/KillSwitchGuard.cpp


        include/sys/UrlScheme.hpp
        src/sys/UrlScheme.cpp

        include/sys/SystemProxy.hpp



        # FenOsa's simple interface
        include/ui/fenosa/Backend.h
        include/ui/fenosa/Dialogs.h
        include/ui/fenosa/EngineBackend.h
        include/ui/fenosa/Home.h
        include/ui/fenosa/Protection.h
        include/ui/fenosa/Quit.h
        include/ui/fenosa/Routes.h
        include/ui/fenosa/RoutesModel.h
        include/routing/PersonalRules.h
        include/ui/fenosa/ServerList.h
        include/ui/fenosa/Shell.h
        include/ui/fenosa/Style.h
        include/ui/fenosa/Subscriptions.h
        include/ui/fenosa/Widgets.h
        src/ui/fenosa/Dialogs.cpp
        include/ui/fenosa/Files.h
        src/ui/fenosa/Files.cpp
        include/ui/fenosa/Motion.h
        src/ui/fenosa/Motion.cpp
        include/ui/fenosa/ProgramPicker.h
        include/ui/fenosa/ProgramFamily.h
        include/ui/fenosa/ProgramIcon.h
        include/ui/fenosa/WindowsVariants.h
        include/ui/fenosa/RoutePrograms.h
        src/ui/fenosa/ProgramPicker.cpp
        include/ui/fenosa/Question.h
        src/ui/fenosa/Question.cpp
        include/ui/fenosa/Refusal.h
        src/ui/fenosa/Refusal.cpp
        include/ui/fenosa/SignIn.h
        src/ui/fenosa/SignIn.cpp
        include/ui/fenosa/Questions.h
        src/ui/fenosa/Questions.cpp
        include/ui/fenosa/Documents.h
        src/ui/fenosa/Documents.cpp
        include/ui/fenosa/Import.h
        src/ui/fenosa/Import.cpp
        src/ui/fenosa/EngineBackend.cpp
        src/ui/fenosa/Flags.cpp
        src/ui/fenosa/Home.cpp
        src/ui/fenosa/Protection.cpp
        src/ui/fenosa/Quit.cpp
        src/ui/fenosa/Routes.cpp
        src/ui/fenosa/ServerList.cpp
        src/ui/fenosa/ServerTags.cpp
        src/ui/fenosa/Shell.cpp
        src/ui/fenosa/Style.cpp
        src/ui/fenosa/Subscriptions.cpp
        src/ui/fenosa/Widgets.cpp
        src/ui/fenosa/Backups.cpp
        src/ui/fenosa/Codes.cpp
        include/ui/fenosa/ConfigView.h
        src/ui/fenosa/ConfigView.cpp
        src/ui/fenosa/Diagnostics.cpp
        include/ui/fenosa/Settings.h
        src/ui/fenosa/SettingsAccess.cpp
        src/ui/fenosa/SettingsPerformance.cpp
        src/ui/fenosa/SettingsRules.cpp
        include/ui/fenosa/Sheet.h
        src/ui/fenosa/Sheet.cpp
        include/ui/fenosa/Tray.h
        include/ui/fenosa/DesktopShortcut.h
        src/ui/fenosa/DesktopShortcut.cpp
        src/ui/fenosa/Tray.cpp
        include/ui/fenosa/Window.h
        src/ui/fenosa/Window.cpp
        include/ui/fenosa/Release.h
        include/ui/fenosa/Updates.h
        src/ui/fenosa/Updates.cpp
        res/fenosa.qrc

        res/app.qrc
        ${WINDOWS_VERSION_RC}
        include/stats/connections/connectionLister.hpp
        src/stats/connectionLister/connectionLister.cpp
        include/sys/windows/eventHandler.h
        include/configs/common/OutboundFactory.h
        include/configs/common/Protocols.h

        # common impl
        src/configs/common/Protocols.cpp
        include/configs/parts/Dial.h
        src/configs/parts/Dial.cpp
        include/configs/parts/Fragment.h
        src/configs/parts/Fragment.cpp
        include/configs/parts/Multiplex.h
        src/configs/parts/Multiplex.cpp
        include/configs/parts/Part.h
        include/configs/parts/Quic.h
        src/configs/parts/Quic.cpp
        include/configs/parts/Security.h
        src/configs/parts/Security.cpp
        include/configs/parts/Server.h
        src/configs/parts/Server.cpp
        include/configs/parts/Tls.h
        src/configs/parts/Tls.cpp
        include/configs/parts/TlsChecks.h
        src/configs/parts/TlsChecks.cpp
        include/configs/parts/Transport.h
        src/configs/parts/Transport.cpp
        include/configs/parts/Wire.h
        src/configs/parts/Wire.cpp
        include/configs/common/ResolverSource.h
        src/configs/common/ResolverSource.cpp
        include/configs/common/DnsTunnel.h
        src/configs/common/DnsTunnel.cpp
        include/configs/outbounds/socks.h
        include/configs/outbounds/http.h
        include/configs/outbounds/shadowsocks.h
        include/configs/outbounds/vmess.h
        include/configs/outbounds/trojan.h
        include/configs/outbounds/hysteria.h
        include/configs/outbounds/vless.h
        include/configs/outbounds/tuic.h
        include/configs/outbounds/trusttunnel.h
        include/configs/outbounds/naive.h
        include/configs/outbounds/shadowtls.h
        include/configs/outbounds/anyTLS.h
        include/configs/outbounds/mieru.h
        include/configs/outbounds/snell.h
        include/configs/outbounds/ssh.h
        
        # outbounds impl
        src/configs/outbounds/anyTLS.cpp
        src/configs/outbounds/mieru.cpp
        include/configs/outbounds/MieruProfile.h
        src/configs/outbounds/MieruProfile.cpp
        src/configs/outbounds/snell.cpp
        src/configs/outbounds/http.cpp
        src/configs/outbounds/hysteria.cpp
        src/configs/outbounds/HysteriaClash.cpp
        src/configs/outbounds/HysteriaFinalmask.cpp
        src/configs/outbounds/HysteriaLink.cpp
        include/configs/outbounds/HysteriaRules.h
        src/configs/outbounds/HysteriaRules.cpp
        include/configs/outbounds/HysteriaSettings.h
        src/configs/outbounds/HysteriaSettings.cpp
        include/configs/outbounds/HysteriaSpeed.h
        src/configs/outbounds/HysteriaSpeed.cpp
        src/configs/outbounds/shadowsocks.cpp
        include/configs/outbounds/ShadowsocksPlugin.h
        src/configs/outbounds/ShadowsocksPlugin.cpp
        src/configs/outbounds/socks.cpp
        src/configs/outbounds/ssh.cpp
        include/configs/outbounds/SshKeys.h
        src/configs/outbounds/SshKeys.cpp
        src/configs/outbounds/tailscale.cpp
        src/configs/outbounds/trojan.cpp
        src/configs/outbounds/tuic.cpp
        src/configs/outbounds/trusttunnel.cpp
        src/configs/outbounds/TrustTunnelLink.cpp
        src/configs/outbounds/naive.cpp
        src/configs/outbounds/shadowtls.cpp
        src/configs/outbounds/vless.cpp
        include/configs/outbounds/ForeignConfig.h
        src/configs/outbounds/ForeignConfig.cpp
        include/configs/outbounds/RawOutbound.h
        src/configs/outbounds/RawOutbound.cpp
        include/configs/outbounds/V2RayServer.h
        src/configs/outbounds/V2RayServer.cpp
        include/configs/outbounds/VlessEncryption.h
        src/configs/outbounds/VlessEncryption.cpp
        src/configs/outbounds/vmess.cpp
        src/configs/outbounds/wireguard.cpp
        include/configs/outbounds/masque.h
        src/configs/outbounds/masque.cpp
        include/configs/outbounds/MasqueTunnel.h
        src/configs/outbounds/MasqueTunnel.cpp
        include/configs/outbounds/masqueClient.h
        src/configs/outbounds/masqueClient.cpp
        src/configs/outbounds/MasqueWarpLink.cpp
        include/configs/outbounds/openvpn.h
        src/configs/outbounds/openvpn.cpp
        include/configs/outbounds/AmneziaWg.h
        src/configs/outbounds/AmneziaWg.cpp
        include/configs/outbounds/Ikev2Syntax.h
        src/configs/outbounds/Ikev2Syntax.cpp
        src/configs/outbounds/OpenConnectChecks.cpp
        src/configs/outbounds/OpenVpnChecks.cpp
        include/configs/outbounds/OpenVpnSyntax.h
        src/configs/outbounds/OpenVpnSyntax.cpp
        include/configs/outbounds/TailscaleState.h
        src/configs/outbounds/TailscaleState.cpp
        include/configs/parts/VpnSettings.h
        src/configs/parts/VpnSettings.cpp
        src/configs/files/WireguardFile.cpp
        src/configs/outbounds/WireguardLink.cpp
        include/configs/outbounds/WireguardNoise.h
        src/configs/outbounds/WireguardNoise.cpp
        include/configs/outbounds/tailscale.h
        include/configs/outbounds/wireguard.h
        include/configs/outbounds/openconnect.h
        src/configs/outbounds/openconnect.cpp
        include/configs/outbounds/ikev2.h
        src/configs/outbounds/ikev2.cpp
        include/configs/outbounds/dnstt.h
        src/configs/outbounds/dnstt.cpp
        include/configs/outbounds/DnsTunnelServer.h
        src/configs/outbounds/DnsTunnelServer.cpp
        include/configs/outbounds/FlatToml.h
        src/configs/outbounds/FlatToml.cpp
        src/configs/outbounds/MasterDnsLink.cpp
        src/configs/outbounds/SlipNetLink.cpp
        include/configs/outbounds/masterdns.h
        src/configs/outbounds/masterdns.cpp
        src/configs/outbounds/custom.cpp
        include/configs/generate.h
        include/configs/ConfigBuild.h
        include/configs/DnsAddress.h
        include/configs/EndpointOverride.h
        include/configs/RuleSetMirror.h
        src/configs/RuleSetMirror.cpp
        src/configs/RuleSetMirrorSetting.cpp
        include/configs/Warp.h
        include/configs/common/utils.h
        src/configs/common/utils.cpp
        src/configs/common/DnstLinkText.cpp
        src/configs/common/LinkText.cpp
        include/configs/common/ResolverLine.h
        src/configs/common/ResolverLine.cpp
        src/configs/common/XrayChoice.cpp
        include/configs/common/XrayFinalmask.h
        src/configs/common/XrayFinalmask.cpp
        src/configs/common/XrayListener.cpp
        include/configs/common/XrayObject.h
        src/configs/common/XrayObject.cpp
        include/configs/common/XrayOutbound.h
        src/configs/common/XrayOutbound.cpp
        include/configs/common/XrayReport.h
        include/configs/common/XrayTls.h
        src/configs/common/XrayTls.cpp
        include/configs/common/XrayTransports.h
        src/configs/common/XrayTransports.cpp
        src/configs/common/XrayUpgrade.cpp
        include/configs/common/XrayXDrive.h
        src/configs/common/XrayXDrive.cpp
        include/configs/common/XrayXdns.h
        src/configs/common/XrayXdns.cpp
        include/configs/common/XrayXhttp.h
        src/configs/common/XrayXhttp.cpp
        src/configs/common/XrayXhttpClash.cpp
        include/configs/outbounds/custom.h
        include/configs/outbounds/chain.h
        include/configs/outbounds/autoselector.h
        src/configs/outbounds/autoselector.cpp
        include/configs/outbounds/direct.h
        src/configs/outbounds/Serverless.cpp
        include/configs/AutoSelectorPlan.h
        src/configs/AutoSelectorPlan.cpp
        include/configs/build/Basics.h
        include/configs/build/Bridges.h
        src/configs/build/Bridges.cpp
        src/configs/build/Builder.cpp
        include/configs/build/Chain.h
        src/configs/build/Chain.cpp
        include/configs/build/Check.h
        src/configs/build/Check.cpp
        include/configs/build/Dns.h
        src/configs/build/Dns.cpp
        src/configs/build/DnsAddress.cpp
        include/configs/build/DnsRules.h
        src/configs/build/DnsRules.cpp
        include/configs/build/Draft.h
        src/configs/build/Endpoint.cpp
        include/configs/ExitThrough.h
        include/configs/build/Inbounds.h
        src/configs/build/Inbounds.cpp
        include/configs/build/Literals.h
        include/configs/build/Lookup.h
        src/configs/build/Lookup.cpp
        include/configs/build/Outbounds.h
        src/configs/build/Outbounds.cpp
        include/configs/build/Route.h
        src/configs/build/Route.cpp
        include/configs/RouteRuleOrigin.h
        include/configs/build/Selector.h
        src/configs/build/Selector.cpp
        include/configs/build/Survey.h
        src/configs/build/Survey.cpp
        include/configs/build/Tags.h
        src/configs/build/TestConfig.cpp
        include/configs/build/WarpExit.h
        src/configs/build/WarpExit.cpp
        include/configs/build/XrayConfig.h
        src/configs/build/XrayConfig.cpp
        include/stats/autoselector/AutoSelectorMonitor.hpp
        src/stats/autoselector/AutoSelectorMonitor.cpp
        include/configs/outbounds/extracore.h
        src/configs/outbounds/extracore.cpp
        include/configs/common/xrayStreamSetting.h
        include/configs/outbounds/xrayVless.h
        include/configs/common/xrayMultiplex.h
        src/configs/common/xrayMultiplex.cpp
        src/configs/common/xrayStreamSetting.cpp
        src/configs/outbounds/xrayVless.cpp

        include/database/Database.h
        src/database/Database.cpp
        include/database/DbErrors.h
        src/database/DbErrors.cpp
        include/database/BackupParts.h
        include/database/PartialCopy.h
        src/database/PartialCopy.cpp
        include/database/EntityIds.h
        src/database/EntityIds.cpp
        include/database/StatsFile.h
        src/database/StatsFile.cpp
        include/database/DataUpgrades.h
        src/database/DataUpgrades.cpp
        include/database/LiveObjects.h
        include/database/ProfilesRepo.h
        include/database/GroupsRepo.h
        include/database/RoutesRepo.h
        include/database/OtpProfilesRepo.h
        include/database/IpListsRepo.h
        include/database/SettingsRepo.h
        include/database/TrafficStatsRepo.h
        include/database/MarkersRepo.h

        include/database/entities/Profile.h
        include/database/entities/Group.h
        include/database/entities/SubscriptionOptions.h
        include/database/entities/GroupSort.h
        include/database/entities/RouteProfile.h
        include/database/entities/RouteDns.h
        include/database/entities/RawRoute.h
        include/database/entities/RouteSharing.h
        include/database/entities/EndpointSharing.h
        include/database/entities/RouteRule.h
        include/database/entities/RuleAttributes.h
        include/database/entities/RuleTypes.h
        include/database/entities/RuleSets.h
        include/database/entities/RuleImport.h
        include/database/entities/OtpProfile.h
        include/database/entities/IpList.h
        include/database/entities/EndpointSource.h

        src/database/entities/Profile.cpp
        src/database/entities/Group.cpp
        src/database/entities/SubscriptionOptions.cpp
        src/database/entities/RouteProfile.cpp
        src/database/entities/SimpleRules.cpp
        src/database/entities/RouteDns.cpp
        src/database/entities/RawRoute.cpp
        src/database/entities/RouteSharing.cpp
        src/database/entities/EndpointSharing.cpp
        src/database/entities/RouteRule.cpp
        src/database/entities/RuleAttributes.cpp
        src/database/entities/RuleChecks.cpp
        src/database/entities/RuleTypes.cpp
        src/database/entities/RuleSets.cpp
        src/database/entities/RuleImport.cpp
        src/database/entities/OtpProfile.cpp
        src/database/entities/EndpointSource.cpp

        src/database/ProfilesRepo.cpp
        src/database/GroupsRepo.cpp
        src/database/GroupSorting.cpp
        src/database/RoutesRepo.cpp
        src/database/OtpProfilesRepo.cpp
        src/database/IpListsRepo.cpp
        src/database/TrafficStatsRepo.cpp
        src/database/MarkersRepo.cpp

        include/database/DatabaseManager.h
        src/database/DatabaseManager.cpp
        include/database/Choices.h
        src/database/OpenDatabase.cpp

        include/database/SettingsValues.h
        include/database/SettingsSchema.h
        src/database/SettingsSchema.cpp
        include/database/SettingsRepo.h
        src/database/SettingsRepo.cpp
        src/warp/WarpAccount.cpp
        include/warp/WarpAccount.h
)

if (NOT APPLE AND Qt6_VERSION VERSION_GREATER_EQUAL 6.9.0)
    list(APPEND PROJECT_SOURCES res/EmojiFont.qrc)
endif ()
list(APPEND PROJECT_SOURCES res/EmojiFontWin.qrc)
if (Qt6_VERSION VERSION_GREATER_EQUAL 6.9.0)
    # rcc's default threshold leaves these TTFs uncompressed.
    set_property(SOURCE res/EmojiFont.qrc res/EmojiFontWin.qrc
            PROPERTY AUTORCC_OPTIONS "--compress-algo;zlib;--compress;9;--threshold;5")
endif ()

# Portable headless glue (sys layer, no <windows.h>), right before the engine block so it only regroups the trailing batches.
set(HEADLESS_SYS_SOURCES
        include/sys/ServiceManager.hpp
        src/sys/ServiceManager.cpp
        include/sys/HostPresence.hpp
        src/sys/HostPresence.cpp
        include/sys/HostTun.hpp
        src/sys/HostTun.cpp
)
list(APPEND PROJECT_SOURCES ${HEADLESS_SYS_SOURCES})

# Appended last so engine TUs form trailing MSVC unity batches: adding one never regroups the batches above.
set(ENGINE_SOURCES
        include/engine/EngineTypes.h
        include/engine/EngineControl.h
        include/engine/EnginePolicy.h
        include/engine/FrontEnd.h
        include/engine/EngineText.h
        include/engine/ThreadCheck.h
        include/engine/Lifecycle.h
        src/engine/Lifecycle.cpp
        include/engine/EngineEvents.h
        src/engine/EngineEvents.cpp
        include/engine/app/ConfigDump.h
        src/engine/app/ConfigDump.cpp
        include/engine/vpn/VpnAuth.h
        include/engine/vpn/VpnEndpoints.h
        src/engine/vpn/VpnEndpoints.cpp
        include/engine/services/ServiceTypes.h
        include/engine/services/ServiceAnswers.h
        src/engine/services/ServiceAnswers.cpp
        include/engine/services/FieldReader.h
        src/engine/services/FieldReader.cpp
        include/engine/services/ImportService.h
        src/engine/services/ImportService.cpp
        include/engine/services/GroupService.h
        src/engine/services/GroupService.cpp
        include/engine/services/ProfileService.h
        src/engine/services/ProfileService.cpp
        src/engine/services/ProfileConfig.cpp
        include/engine/services/SettingsRegistry.h
        src/engine/services/SettingsRegistry.cpp
        include/engine/services/ApiSettings.h
        src/engine/services/ApiSettings.cpp
        src/engine/services/PortConflict.cpp
        include/engine/services/SettingsService.h
        src/engine/services/SettingsService.cpp
        include/engine/services/BackupArchive.h
        src/engine/services/BackupArchive.cpp
        include/engine/services/BackupDatabase.h
        src/engine/services/BackupDatabase.cpp
        include/engine/services/BackupFile.h
        src/engine/services/BackupFile.cpp
        include/engine/services/WebDavBackup.h
        src/engine/services/WebDavBackup.cpp
        include/engine/services/WebDavClient.h
        src/engine/services/WebDavClient.cpp
        include/engine/services/WebDavFolder.h
        src/engine/services/WebDavFolder.cpp
        include/engine/services/WebDavIndex.h
        src/engine/services/WebDavIndex.cpp
        include/engine/services/WebDavListing.h
        src/engine/services/WebDavListing.cpp
        include/engine/services/AssetUpdates.h
        src/engine/services/GeoAssets.cpp
        src/engine/services/GeoErrors.cpp
        src/engine/services/RuleSetUpdates.cpp
        include/engine/services/StatsService.h
        src/engine/services/StatsService.cpp
        include/engine/services/RouteService.h
        src/engine/services/RouteService.cpp
        include/engine/services/RouteDraft.h
        src/engine/services/RouteDraft.cpp
        include/engine/services/RuleJson.h
        src/engine/services/RuleJson.cpp
        include/engine/services/WarpService.h
        src/engine/services/WarpService.cpp
        include/engine/tests/TestObserver.h
        include/engine/tests/TestRunner.h
        src/engine/tests/TestRunner.cpp
        include/engine/tests/BoxTest.h
        include/engine/tests/TestTypes.h
        include/engine/tests/CorePoll.h
        src/engine/tests/CorePoll.cpp
        include/engine/tests/ExitLookup.h
        src/engine/tests/ExitLookup.cpp
        include/engine/tests/SpeedMeter.h
        src/engine/tests/SpeedMeter.cpp
        include/engine/tests/SpeedTest.h
        src/engine/tests/SpeedTest.cpp
        include/engine/tests/TestDeadlines.h
        src/engine/tests/TestDeadlines.cpp
        include/engine/tests/TestPasses.h
        src/engine/tests/TestPasses.cpp
        include/engine/tests/TestResults.h
        src/engine/tests/TestResults.cpp
        include/engine/tests/TestSession.h
        src/engine/tests/TestSession.cpp
        include/engine/tests/TestTarget.h
        src/engine/tests/TestTarget.cpp
        include/engine/tests/UrlTest.h
        src/engine/tests/UrlTest.cpp
        include/engine/tests/UrlTestCleanup.h
        src/engine/tests/UrlTestCleanup.cpp
        include/engine/autoselector/AutoSelectorController.h
        src/engine/autoselector/AutoSelectorController.cpp
        include/engine/autoselector/MemberRanking.h
        src/engine/autoselector/MemberRanking.cpp
        include/engine/connection/ConnectionManager.h
        src/engine/connection/ConnectionManager.cpp
        include/engine/connection/CoreRun.h
        src/engine/connection/CoreRun.cpp
        include/engine/connection/OrderedWork.h
        src/engine/connection/OrderedWork.cpp
        include/engine/connection/ProfileRunner.h
        src/engine/connection/ProfileRunner.cpp
        include/engine/connection/RestartHints.h
        src/engine/connection/RestartHints.cpp
        include/engine/connection/RunState.h
        src/engine/connection/RunState.cpp
        include/engine/connection/SystemProxySwitch.h
        src/engine/connection/SystemProxySwitch.cpp
        include/engine/connection/TunAccess.h
        src/engine/connection/TunAccess.cpp
        include/engine/vpn/VpnAuthController.h
        src/engine/vpn/VpnAuthController.cpp
        include/engine/vpn/VpnReport.h
        src/engine/vpn/VpnReport.cpp
        include/engine/vpn/VpnSavedAnswer.h
        src/engine/vpn/VpnSavedAnswer.cpp
        include/engine/app/ExitController.h
        src/engine/app/ExitController.cpp
        include/engine/EngineHost.h
        src/engine/EngineHost.cpp
        include/engine/RuntimeOptions.h
        include/engine/app/ExitCodes.h
        include/engine/headless/ApiListener.h
        src/engine/headless/ApiListener.cpp
        include/engine/headless/ApiOptions.h
        src/engine/headless/ApiOptions.cpp
        include/engine/headless/ApiPort.h
        src/engine/headless/ApiPort.cpp
        include/engine/headless/BootHistory.h
        src/engine/headless/BootHistory.cpp
        include/engine/headless/BootRecord.h
        src/engine/headless/BootRecord.cpp
        include/engine/headless/BootResume.h
        src/engine/headless/BootResume.cpp
        include/engine/headless/ClientCommands.h
        src/engine/headless/ClientCommands.cpp
        include/engine/headless/CommandLine.h
        src/engine/headless/CommandLine.cpp
        src/engine/headless/CommandLineHelp.cpp
        include/engine/headless/Console.h
        src/engine/headless/Console.cpp
        include/engine/headless/CoreWatch.h
        src/engine/headless/CoreWatch.cpp
        include/engine/headless/DataPlace.h
        src/engine/headless/DataPlace.cpp
        include/engine/headless/ExitDesk.h
        src/engine/headless/ExitDesk.cpp
        include/engine/headless/FolderOwners.h
        src/engine/headless/FolderOwners.cpp
        include/engine/headless/InstanceClient.h
        src/engine/headless/InstanceClient.cpp
        include/engine/headless/InstanceName.h
        src/engine/headless/InstanceName.cpp
        include/engine/headless/InstanceServer.h
        src/engine/headless/InstanceServer.cpp
        include/engine/headless/OpenFailure.h
        src/engine/headless/OpenFailure.cpp
        include/engine/headless/Policy.h
        src/engine/headless/Policy.cpp
        include/engine/headless/Predecessor.h
        src/engine/headless/Predecessor.cpp
        include/engine/headless/RestartMode.h
        src/engine/headless/RestartMode.cpp
        include/engine/headless/Run.h
        src/engine/headless/Run.cpp
        include/engine/headless/Runtime.h
        src/engine/headless/Runtime.cpp
        include/engine/headless/ServerRun.h
        src/engine/headless/ServerRun.cpp
        include/engine/headless/ServiceLink.h
        src/engine/headless/ServiceLink.cpp
        include/engine/headless/StartAgain.h
        src/engine/headless/StartAgain.cpp
        include/engine/headless/Status.h
        src/engine/headless/Status.cpp
        include/engine/headless/UnixSignals.h
        src/engine/headless/UnixSignals.cpp
        include/engine/headless/Words.h
        include/engine/headless/preflight/ApiPlan.h
        src/engine/headless/preflight/ApiPlan.cpp
        src/engine/headless/preflight/BuildCheck.cpp
        include/engine/headless/preflight/Checks.h
        include/engine/headless/preflight/CoreReport.h
        src/engine/headless/preflight/CoreReport.cpp
        src/engine/headless/preflight/DeviceIdCheck.cpp
        src/engine/headless/preflight/FolderCheck.cpp
        include/engine/headless/preflight/Listeners.h
        src/engine/headless/preflight/Listeners.cpp
        src/engine/headless/preflight/NeighboursCheck.cpp
        include/engine/headless/preflight/Owner.h
        src/engine/headless/preflight/Owner.cpp
        src/engine/headless/preflight/OwnerCheck.cpp
        include/engine/headless/preflight/Paths.h
        src/engine/headless/preflight/Paths.cpp
        src/engine/headless/preflight/PortCheck.cpp
        include/engine/headless/preflight/Preflight.h
        src/engine/headless/preflight/Preflight.cpp
        include/engine/headless/preflight/Report.h
        src/engine/headless/preflight/Report.cpp
        include/engine/headless/preflight/Rights.h
        src/engine/headless/preflight/RightsChecks.cpp
        src/engine/headless/preflight/RightsElsewhere.cpp
        src/engine/headless/preflight/RightsLinux.cpp
        src/engine/headless/preflight/RightsMacOS.cpp
        src/engine/headless/preflight/RightsWindows.cpp
        src/engine/headless/preflight/SettingsCheck.cpp
        include/engine/headless/preflight/SettingsPeek.h
        src/engine/headless/preflight/SettingsPeek.cpp
        src/engine/headless/preflight/SupervisorCheck.cpp
        src/engine/headless/preflight/TlsCheck.cpp
        include/engine/supervisor/LastWords.h
        src/engine/supervisor/LastWords.cpp
        include/engine/supervisor/RestartPolicy.h
        src/engine/supervisor/RestartPolicy.cpp
        include/engine/supervisor/CoreOutput.h
        src/engine/supervisor/CoreOutput.cpp
        # Last: the <windows.h> macros must not reach a later file of the same unity batch.
        include/engine/supervisor/CoreProcess.h
        src/engine/supervisor/CoreProcess.cpp
        include/engine/supervisor/CoreSupervisor.h
        src/engine/supervisor/CoreSupervisor.cpp
        include/engine/supervisor/CorePeer.h
        src/engine/supervisor/CorePeer.cpp
)
list(APPEND PROJECT_SOURCES ${ENGINE_SOURCES})
# Windows only (cmake/windows/windows.cmake); empty elsewhere.
list(APPEND PROJECT_SOURCES ${PLATFORM_HEADLESS_SOURCES})

# Qt exe
qt_add_executable(FenOsa
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
)

option(FENOSA_ENGINE_LINT "Check the engine/UI boundary on every build" ON)
if (FENOSA_ENGINE_LINT)
    add_custom_target(engine_boundary
            COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/cmake/EngineBoundary.cmake
            COMMENT "Checking the engine/UI boundary"
            VERBATIM)
    add_dependencies(FenOsa engine_boundary)
endif ()

# Target

set_property(TARGET FenOsa PROPERTY AUTOUIC ON)
set_property(TARGET FenOsa PROPERTY AUTOMOC ON)
set_property(TARGET FenOsa PROPERTY AUTORCC ON)

# Target Source macOS

set(MACOSX_ICON ${CMAKE_SOURCE_DIR}/res/FenOsa.icns ${CMAKE_SOURCE_DIR}/res/Assets.car)
if (APPLE)
    target_sources(FenOsa PRIVATE ${MACOSX_ICON})
endif ()

set_target_properties(FenOsa PROPERTIES
        OUTPUT_NAME "Feno"
        MACOSX_BUNDLE_ICON_FILE "FenOsa.icns"
        RESOURCE "${MACOSX_ICON}"
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/res/MacOSXBundleInfo.plist
        MACOSX_BUNDLE_GUI_IDENTIFIER app.fenosa.desktop
        MACOSX_BUNDLE_BUNDLE_NAME "Feno"
        MACOSX_BUNDLE_BUNDLE_VERSION "${FENOSA_VERSION_MAJOR}.${FENOSA_VERSION_MINOR}.${FENOSA_VERSION_PATCH}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${FENOSA_VERSION_MAJOR}.${FENOSA_VERSION_MINOR}.${FENOSA_VERSION_PATCH}"
        MACOSX_BUNDLE TRUE
        WIN32_EXECUTABLE TRUE
)

if (WIN32 AND MSVC AND NOT DEFINED CMAKE_UNITY_BUILD)
    set_target_properties(FenOsa PROPERTIES UNITY_BUILD ON)
endif ()
set_property(SOURCE "3rdparty/SQLiteCpp/src/sqlite3.c" PROPERTY SKIP_UNITY_BUILD_INCLUSION ON)
set_property(SOURCE "3rdparty/monocypher/monocypher.c" PROPERTY SKIP_UNITY_BUILD_INCLUSION ON)

# Verified to link. OMIT_VIRTUALTABLE/VIEW/ANALYZE/CTE/WINDOWFUNC/DECLTYPE all break this build.
target_compile_definitions(FenOsa PRIVATE
        SQLITE_DQS=0
        SQLITE_DEFAULT_MEMSTATUS=0
        SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
        SQLITE_LIKE_DOESNT_MATCH_BLOBS
        SQLITE_MAX_EXPR_DEPTH=0
        SQLITE_UNTESTABLE
        SQLITE_OMIT_DEPRECATED
        SQLITE_OMIT_SHARED_CACHE
        SQLITE_OMIT_PROGRESS_CALLBACK
        SQLITE_OMIT_AUTHORIZATION
        SQLITE_OMIT_LOAD_EXTENSION
        SQLITE_OMIT_COMPLETE
        SQLITE_OMIT_GET_TABLE
        SQLITE_OMIT_TRACE
        SQLITE_OMIT_UTF16
        SQLITE_OMIT_INCRBLOB
        SQLITE_OMIT_DESERIALIZE
        SQLITE_OMIT_JSON
)

# Target Source Translations

set(TS_FILES
        res/translations/ru_RU.ts
)
set(LUPDATE_OPTIONS
        -locations none -no-obsolete
)
# lupdate sees only the include paths of the target. Without the project folder it cannot find EngineText.h and files its
# texts under "EngineText" instead of "Engine".
target_include_directories(FenOsa PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
qt_add_lupdate(FenOsa TS_FILES ${TS_FILES} OPTIONS ${LUPDATE_OPTIONS})
qt_add_lrelease(FenOsa TS_FILES ${TS_FILES} QM_FILES_OUTPUT_VARIABLE QM_FILES)

configure_file(res/translations/translations.qrc ${CMAKE_BINARY_DIR} COPYONLY)
target_sources(FenOsa PRIVATE ${CMAKE_BINARY_DIR}/translations.qrc)

# Target Link

target_link_libraries(FenOsa PRIVATE
        Qt6::Widgets Qt6::Network ${QT_DBUS_LIBRARY}
        Threads::Threads
        myproto
        ${PLATFORM_LIBRARIES}
)

qt_finalize_executable(FenOsa)

if(WIN32)
    target_link_libraries(FenOsa PRIVATE dwmapi)
endif()
