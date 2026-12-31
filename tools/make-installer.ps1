# Builds the Windows installer, bin\installer\TotalMixAccess-<version>-setup.exe, with Inno Setup 6.
#
#   tools\make-installer.ps1                    uses bin\x64\Release
#   tools\make-installer.ps1 -BinDir <folder>   uses another build, such as build\win\Release
#
# The version comes from project() in CMakeLists.txt. Inno Setup: winget install JRSoftware.InnoSetup
param(
    [string]$BinDir = (Join-Path $PSScriptRoot '..\bin\x64\Release'),
    [string]$OutputDir = (Join-Path $PSScriptRoot '..\bin\installer')
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..')

$match = Select-String -Path (Join-Path $root 'CMakeLists.txt') -Pattern 'project\(TotalMixAccess VERSION ([0-9.]+)'
if (-not $match) { throw 'Could not find the version in CMakeLists.txt: expected a line like project(TotalMixAccess VERSION 1.2.3 ...).' }
$version = $match.Matches[0].Groups[1].Value

$BinDir = (Resolve-Path $BinDir).Path
foreach ($f in 'TotalMixAccess.exe', 'nvdaControllerClient.dll') {
    if (-not (Test-Path (Join-Path $BinDir $f))) { throw "$f is missing from $BinDir. Build the Release configuration first." }
}

$iscc = @(
    (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
    (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'),
    (Join-Path $env:ProgramFiles 'Inno Setup 6\ISCC.exe')
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 is not installed. Install it with: winget install JRSoftware.InnoSetup' }

& $iscc /Qp "/DAppVersion=$version" "/DBinDir=$BinDir" "/DOutputDir=$OutputDir" (Join-Path $root 'installer\TotalMixAccess.iss')
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed with exit code $LASTEXITCODE; its messages are above." }
Write-Output "Installer built: $(Join-Path (Resolve-Path $OutputDir) "TotalMixAccess-$version-setup.exe")"
