$ErrorActionPreference = 'Stop'
$stage = (Get-Location).Path
$target = Split-Path -Parent $stage
if ((Split-Path -Leaf $stage) -notlike '.fenosa-update-*') { throw 'Invalid staging location' }
$old = Get-Process -Id ([int]$env:FENOSA_PID) -ErrorAction SilentlyContinue
if ($old -and !$old.WaitForExit(90000)) { throw 'Feno is still running' }
$backup = New-Item -ItemType Directory -Path (Join-Path $stage 'previous')
try {
    foreach ($name in 'Feno.exe','FenoCore.exe','FenoCore.signed','libcronet.dll','rule-sets','NOTICE.md','LICENSE.txt') {
        $path = Join-Path $target $name
        $new = Join-Path $stage "Feno\$name"
        if (!(Test-Path -LiteralPath $new)) { continue }
        if (Test-Path -LiteralPath $path) { Move-Item -LiteralPath $path -Destination $backup.FullName }
        Move-Item -LiteralPath $new -Destination $target
    }
    # The list of programs in the settings of Windows shows the version that the setup wrote there.
    $entry = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{BA1BC67A-5EE4-4D9F-9D8F-E46095A6ACFB}_is1'
    $installed = Get-ItemProperty -LiteralPath $entry -ErrorAction SilentlyContinue
    if ($installed -and "$($installed.InstallLocation)".TrimEnd('\') -eq $target.TrimEnd('\')) {
        $version = (Get-Item -LiteralPath (Join-Path $target 'Feno.exe')).VersionInfo.ProductVersion
        if ($version -match '^\d+\.\d+\.\d+') { Set-ItemProperty -LiteralPath $entry -Name DisplayVersion -Value $Matches[0] -ErrorAction SilentlyContinue }
    }
    Start-Process -FilePath (Join-Path $target 'Feno.exe') -WorkingDirectory $target
} catch {
    foreach ($item in (Get-ChildItem -LiteralPath $backup.FullName)) {
        $path = Join-Path $target $item.Name
        if (Test-Path -LiteralPath $path) { Move-Item -LiteralPath $path -Destination $stage }
        Move-Item -LiteralPath $item.FullName -Destination $target
    }
    Start-Process -FilePath (Join-Path $target 'Feno.exe') -WorkingDirectory $target
    throw
}
Set-Location -LiteralPath $target
# Set-Location moves only PowerShell. Windows keeps a folder that a process still stands in.
[Environment]::CurrentDirectory = $target
Remove-Item -LiteralPath $stage -Recurse
