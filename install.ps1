$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root 'build'

cmake -S $Root -B $BuildDir -DCMAKE_BUILD_TYPE=Release
cmake --build $BuildDir --config Release
ctest --test-dir $BuildDir -C Release --output-on-failure

$Candidates = @(
    (Join-Path $BuildDir 'vulpin.exe'),
    (Join-Path $BuildDir 'Release\vulpin.exe')
)
$BuiltExe = $Candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $BuiltExe) {
    throw "Build succeeded, but vulpin.exe was not found in '$BuildDir'."
}

$InstallDir = Join-Path $env:LOCALAPPDATA 'Programs\Vulpin'
New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
Copy-Item -Force $BuiltExe (Join-Path $InstallDir 'vulpin.exe')

$UserPath = [Environment]::GetEnvironmentVariable('Path', 'User')
$PathEntries = @($UserPath -split ';' | Where-Object { $_ })
if (-not ($PathEntries | Where-Object { $_.TrimEnd([IO.Path]::DirectorySeparatorChar) -ieq $InstallDir.TrimEnd([IO.Path]::DirectorySeparatorChar) })) {
    $PathEntries += $InstallDir
    [Environment]::SetEnvironmentVariable('Path', ($PathEntries -join ';'), 'User')
}
$env:Path = "$InstallDir;$env:Path"

Write-Host "Vulpin 1.1.1 installed to $InstallDir :)" -ForegroundColor Green
Write-Host 'Verify with: vulpin --version' -ForegroundColor Cyan
Write-Host 'Open a new terminal if another PowerShell session does not find vulpin.' -ForegroundColor Yellow
