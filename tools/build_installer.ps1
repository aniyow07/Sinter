# Builds the setup wizard: the app (release), the folder it installs, then the wizard itself.
#
#   powershell -File tools\build_installer.ps1 -ModelsUrl <where our converted models are>
#
# Needs Inno Setup 6.7 and, in models\, the files that README.md says how to make.
# Result: build\installer\SinterSetup.exe
# -Mirror takes every download from one address instead, by the names in installer\models.iss, to
# try the wizard without the internet; -CublasSha is then the checksum of its cublas.zip.
param([Parameter(Mandatory)][string]$ModelsUrl, [string]$Mirror, [string]$CublasSha, [switch]$SkipBuild)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not $SkipBuild) {
  & "$PSScriptRoot\build.ps1" -Preset release -Target sinter
  & "$PSScriptRoot\build.ps1" -Preset release -Target sinter_convert_demucs
}
$app = Join-Path $root "build\installer\app"
if (Test-Path $app) { Remove-Item $app -Recurse -Force }  # no leftovers of an earlier version
cmake --install build\release --component app --prefix $app | Out-Null
if ($LASTEXITCODE -ne 0) { throw "collecting the files failed" }

if ((Get-Content CMakeLists.txt -Raw) -notmatch 'project\(sinter VERSION ([\d.]+)') { throw "no version in CMakeLists.txt" }
$version = $Matches[1]
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") |
  Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup 6 is not installed" }
$defines = @("/DAppVersion=$version", "/DModelsUrl=$($ModelsUrl.TrimEnd('/'))")
if ($Mirror) { $defines += "/DMirror=$Mirror" }
if ($CublasSha) { $defines += "/DCublasSha=$CublasSha" }
& $iscc /Q @defines installer\sinter.iss
if ($LASTEXITCODE -ne 0) { throw "building the wizard failed" }
Get-Item build\installer\SinterSetup.exe | Select-Object FullName, Length
