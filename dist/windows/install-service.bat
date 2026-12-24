@echo off
rem Installs FenOsa as a Windows service that runs headless as LocalSystem. From an elevated prompt:
rem   install-service.bat ["C:\Program Files\FenOsa\FenOsa.exe"]
rem The service runs as SYSTEM, so FenOsa.exe must sit in a folder only administrators can write:
rem install FenOsa for all users (Program Files), not for one user under AppData.
setlocal

set "EXE=%~1"
if not defined EXE set "EXE=%ProgramFiles%\FenOsa\FenOsa.exe"
if not exist "%EXE%" (
    echo FenOsa.exe not found: "%EXE%"
    exit /b 1
)
fltmc >nul 2>&1 || (
    echo Run this from an elevated Command Prompt.
    exit /b 1
)
sc.exe query FenOsa >nul 2>&1 && (
    echo The FenOsa service already exists; run uninstall-service.bat first.
    exit /b 1
)

rem No --data-dir: in service mode FenOsa uses ProgramData\FenOsa and creates it for SYSTEM and Administrators only.
sc.exe create FenOsa binPath= "\"%EXE%\" --headless --service" start= delayed-auto obj= LocalSystem DisplayName= "FenOsa (headless)" || exit /b 1
sc.exe description FenOsa "FenOsa proxy manager without a window; manage it with fenosactl."
rem A crash or any non-zero exit (75: restart requested) restarts the service; the failure count resets after a day.
sc.exe failure FenOsa reset= 86400 actions= restart/3000/restart/10000/restart/60000
sc.exe failureflag FenOsa 1
sc.exe start FenOsa
