$ErrorActionPreference = "Stop"
$InstallDir = Join-Path $env:LOCALAPPDATA "NESDR-Receiver"
$SourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path

Write-Host "Installing NESDR Receiver to $InstallDir ..."
New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

Copy-Item -Force (Join-Path $SourceDir "nesdr-receiver.exe") $InstallDir
Copy-Item -Force (Join-Path $SourceDir "nesdr_tests.exe") $InstallDir
Copy-Item -Force (Join-Path $SourceDir "rtlsdr.dll") $InstallDir
Copy-Item -Force (Join-Path $SourceDir "ZADIG.md") $InstallDir

foreach ($sub in @("fonts", "freqdb", "civilian_radio")) {
    $dest = Join-Path $InstallDir $sub
    if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
    Copy-Item -Recurse -Force (Join-Path $SourceDir $sub) $dest
}

$WshShell = New-Object -ComObject WScript.Shell
$ExePath = Join-Path $InstallDir "nesdr-receiver.exe"

$StartMenuLnk = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\NESDR Receiver.lnk"
$sc1 = $WshShell.CreateShortcut($StartMenuLnk)
$sc1.TargetPath = $ExePath
$sc1.WorkingDirectory = $InstallDir
$sc1.Description = "NESDR Receiver (Nooelec NESDR SMArt v5 SDR)"
$sc1.Save()

$DesktopLnk = Join-Path $env:USERPROFILE "Desktop\NESDR Receiver.lnk"
$sc2 = $WshShell.CreateShortcut($DesktopLnk)
$sc2.TargetPath = $ExePath
$sc2.WorkingDirectory = $InstallDir
$sc2.Description = "NESDR Receiver (Nooelec NESDR SMArt v5 SDR)"
$sc2.Save()

Write-Host "Running nesdr_tests.exe ..."
Push-Location $InstallDir
& (Join-Path $InstallDir "nesdr_tests.exe")
$testExit = $LASTEXITCODE
Pop-Location
if ($testExit -ne 0) {
    throw "nesdr_tests.exe failed with exit code $testExit"
}
Write-Host "Installed successfully to $InstallDir"
Write-Host "Shortcuts created:"
Write-Host "  $StartMenuLnk"
Write-Host "  $DesktopLnk"
