$ErrorActionPreference = 'Stop'
$stage = (Get-Location).Path
$target = Split-Path -Parent $stage
if ((Split-Path -Leaf $stage) -notlike '.fenosa-update-*') { throw 'Invalid staging location' }
$old = Get-Process -Id ([int]$env:FENOSA_PID) -ErrorAction SilentlyContinue
if ($old -and !$old.WaitForExit(90000)) { throw 'FenOsa is still running' }
$backup = New-Item -ItemType Directory -Path (Join-Path $stage 'previous')
try {
    foreach ($name in 'FenOsa.exe','FenOsaCore.exe','libcronet.dll','rule-sets','NOTICE.md','LICENSE.txt') {
        $path = Join-Path $target $name
        $new = Join-Path $stage "FenOsa\$name"
        if (Test-Path -LiteralPath $path) { Move-Item -LiteralPath $path -Destination $backup.FullName }
        Move-Item -LiteralPath $new -Destination $target
    }
    Start-Process -FilePath (Join-Path $target 'FenOsa.exe') -WorkingDirectory $target
} catch {
    foreach ($item in (Get-ChildItem -LiteralPath $backup.FullName)) {
        $path = Join-Path $target $item.Name
        if (Test-Path -LiteralPath $path) { Move-Item -LiteralPath $path -Destination $stage }
        Move-Item -LiteralPath $item.FullName -Destination $target
    }
    Start-Process -FilePath (Join-Path $target 'FenOsa.exe') -WorkingDirectory $target
    throw
}
Set-Location -LiteralPath $target
Remove-Item -LiteralPath $stage -Recurse
