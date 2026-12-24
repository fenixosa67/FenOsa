// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

// What stays behind when FenOsa crashes: a memory dump and a short text next to it.

// Not interactive: no message boxes, not even those of Windows; for processes that nobody watches. The files are written all the same.
void Windows_SetCrashHandler(bool interactive = true);

// False for a service: its desktop cannot be seen, and a message box there would wait forever.
bool Windows_WindowStationVisible();

// The files go to the logs' "crashes" folder from here on, before that to %TEMP%. After Logging::Init().
void Windows_SetCrashDumpPath();

// Asks Windows itself to save dumps of FenOsa and the core, for crashes that no handler of ours sees. Works only with administrator
// rights. A process that nobody watches leaves an existing request alone: the app with a window shares it. After the function above.
void Windows_ConfigureWER();

// The same with a folder of the caller's choice, over whatever is there; for the helper with administrator rights.
bool Windows_RegisterWerDumps(const wchar_t *guiExeName, const wchar_t *folder);
