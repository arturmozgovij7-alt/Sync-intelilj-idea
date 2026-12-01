$ErrorActionPreference = 'Stop'

$candidates = @(
    (Join-Path $PSScriptRoot 'build\FounderUpdater.exe'),
    (Join-Path $PSScriptRoot 'FounderUpdater.exe')
)
$exe = $candidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $exe) {
    throw 'FounderUpdater.exe not found. Build it first with: cmake -S . -B build; cmake --build build --config Release'
}

$ini = Join-Path (Split-Path -Parent $exe) 'updater.ini'
if (-not (Test-Path -LiteralPath $ini)) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'updater.ini') -Destination $ini
}

$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
New-Item -Path $runKey -Force | Out-Null
Set-ItemProperty -Path $runKey -Name 'FounderUpdater' -Value ('"' + $exe + '"')
Start-Process -FilePath $exe -WindowStyle Hidden
Write-Host 'FounderUpdater is installed and running in the background.'
