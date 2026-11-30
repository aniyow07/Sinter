# Configure + build a preset from any PowerShell (enters the x64 developer shell first).
# Output also goes to data\logs\run.log, so a build can be watched live:
#   Get-Content data\logs\run.log -Wait -Tail 30
#
#   powershell -File tools\build.ps1 [-Preset debug] [-Target sinter_tests]
param(
  [string]$Preset = "debug",
  [string]$Target = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
Set-Location $root

$log = Join-Path $root "data\logs\run.log"
New-Item -ItemType Directory -Force (Split-Path $log) | Out-Null
"=== $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') build $Preset $Target ===" | ForEach-Object { [IO.File]::AppendAllText($log, "$_`n") }

function Invoke-Logged([string[]]$cmd) {
  # Native tools write progress to stderr (git: "Cloning into..."); in Windows PowerShell 5.1
  # that is an error record, so do not stop on it: the exit code decides.
  $ErrorActionPreference = "Continue"
  # Append as UTF-8 (Tee-Object/Out-File in Windows PowerShell 5.1 would write UTF-16).
  & $cmd[0] $cmd[1..($cmd.Length - 1)] 2>&1 | ForEach-Object {
    $line = "[build] $_"
    [IO.File]::AppendAllText($log, "$line`n")
    $line
  }
  if ($LASTEXITCODE -ne 0) { throw "failed: $($cmd -join ' ')" }
}

Invoke-Logged @("cmake", "--preset", $Preset)
if ($Target) { Invoke-Logged @("cmake", "--build", "--preset", $Preset, "--target", $Target) }
else { Invoke-Logged @("cmake", "--build", "--preset", $Preset) }
"=== $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') build $Preset ${Target}: ok ===" | ForEach-Object { [IO.File]::AppendAllText($log, "$_`n") }
