param(
    [Parameter(Mandatory = $true)][string]$PluginDir,
    [Parameter(Mandatory = $true)][string]$WorkDir,
    [string]$ReaperExe = ""
)

# Slice 7.2: renders the committed REAPER project through portable REAPER and the built
# MorphFX.vst3. Without -ReaperExe the script downloads the pinned installer, verifies its
# SHA-256 and makes a fresh portable install under WorkDir. With -ReaperExe it uses that
# portable folder, rewrites its reaper.ini for the given plugin folder and clears its plugin
# cache before scanning.

$ErrorActionPreference = "Stop"

$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path

function Resolve-UnderRoot([string]$path) {
    if ([System.IO.Path]::IsPathRooted($path)) {
        return [System.IO.Path]::GetFullPath($path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path $root $path))
}

if (-not [string]::IsNullOrWhiteSpace($ReaperExe)) {
    $ReaperExe = Resolve-UnderRoot $ReaperExe
}
$plugin = Resolve-UnderRoot $PluginDir
$work = Resolve-UnderRoot $WorkDir

if (Test-Path $plugin -PathType Leaf) {
    $plugin = Split-Path -Parent $plugin
}
if (-not (Test-Path $plugin)) {
    throw "plugin directory not found: $plugin"
}
if (-not (Test-Path (Join-Path $plugin "MorphFX.vst3"))) {
    throw "MorphFX.vst3 not found in $plugin"
}

New-Item -ItemType Directory -Force -Path $work | Out-Null
Copy-Item -Force (Join-Path $PSScriptRoot "morphfx-project.rpp") (Join-Path $work "morphfx-project.rpp")
Copy-Item -Force (Join-Path $PSScriptRoot "morphfx-input.wav") (Join-Path $work "morphfx-input.wav")
$render = Join-Path $work "morphfx-render.wav"
if (Test-Path $render) {
    Remove-Item -Force $render
}

$pin = "a0f25382ba47f97f8de1159c0caf62cdc2ccf7265082172d32618428c510928e"
if ([string]::IsNullOrWhiteSpace($ReaperExe)) {
    $installer = Join-Path $work "reaper748_x64-install.exe"
    if (-not (Test-Path $installer)) {
        Write-Host "download: REAPER 7.48"
        Invoke-WebRequest -UseBasicParsing -Uri "https://reaper.fm/files/7.x/reaper748_x64-install.exe" -OutFile $installer
    }
    $hash = (Get-FileHash -Algorithm SHA256 $installer).Hash.ToLowerInvariant()
    if ($hash -ne $pin) {
        throw "REAPER installer hash $hash does not match $pin"
    }
    $reaperDir = Join-Path $work "reaper"
    if (Test-Path $reaperDir) {
        Remove-Item -Recurse -Force $reaperDir
    }
    Write-Host "install: portable REAPER"
    $install = Start-Process -FilePath $installer -ArgumentList "/S /PORTABLE /D=$reaperDir" -Wait -PassThru
    if ($install.ExitCode -ne 0) {
        throw "REAPER installer exited $($install.ExitCode)"
    }
    $ReaperExe = Join-Path $reaperDir "reaper.exe"
}
if (-not (Test-Path $ReaperExe)) {
    throw "REAPER not found: $ReaperExe"
}
$reaperDir = Split-Path -Parent $ReaperExe

$config = (Get-Content -Raw (Join-Path $PSScriptRoot "reaper.ini")).Replace("@VSTPATH@", $plugin)
Set-Content -Path (Join-Path $reaperDir "reaper.ini") -Value $config -Encoding ASCII

$cache = Join-Path $reaperDir "reaper-vstplugins64.ini"
if (Test-Path $cache) {
    Remove-Item -Force $cache
}

Write-Host "scan: $plugin"
$scan = Start-Process -FilePath $ReaperExe -ArgumentList "-nosplash -newinst -new" -PassThru
$found = $false
for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Milliseconds 500
    if (Test-Path $cache) {
        $text = Get-Content -Raw -ErrorAction SilentlyContinue $cache
        if ($text -match "MorphFX\.vst3=") {
            $found = $true
            break
        }
    }
    if ($scan.HasExited) {
        break
    }
}
if (-not $scan.HasExited) {
    Stop-Process -Id $scan.Id -Force
    $scan.WaitForExit(5000) | Out-Null
}
if (-not $found) {
    throw "REAPER did not scan MorphFX.vst3 from $plugin"
}

Write-Host "render: morphfx-project.rpp"
$project = Join-Path $work "morphfx-project.rpp"
$renderProcess = Start-Process -FilePath $ReaperExe `
    -ArgumentList "-nosplash -newinst -renderproject `"$project`"" `
    -WorkingDirectory $work -PassThru
if (-not $renderProcess.WaitForExit(60000)) {
    Stop-Process -Id $renderProcess.Id -Force
    throw "REAPER render timed out"
}
if ($renderProcess.ExitCode -ne 0) {
    throw "REAPER render exited $($renderProcess.ExitCode)"
}
if (-not (Test-Path $render)) {
    throw "render output missing: $render"
}
$length = (Get-Item $render).Length
if ($length -le 0) {
    throw "render output is empty: $render"
}
Write-Host "daw render: $render ($length bytes)"
