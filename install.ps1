$ErrorActionPreference = "Stop"

& "$PSScriptRoot\build.bat"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$dest = Join-Path $env:LOCALAPPDATA "mg"
New-Item -ItemType Directory -Force -Path $dest | Out-Null
Copy-Item -Force "$PSScriptRoot\mg.exe" (Join-Path $dest "mg.exe")

$icoSrc = Join-Path $PSScriptRoot "assets\mg.ico"
if (Test-Path $icoSrc) {
    $icoDest = Join-Path $dest "mg.ico"
    Copy-Item -Force $icoSrc $icoDest
    New-Item -Path "HKCU:\Software\Classes\.mg" -Force | Out-Null
    Set-ItemProperty -Path "HKCU:\Software\Classes\.mg" -Name "(Default)" -Value "MountainGoat.File"
    New-Item -Path "HKCU:\Software\Classes\MountainGoat.File" -Force | Out-Null
    Set-ItemProperty -Path "HKCU:\Software\Classes\MountainGoat.File" -Name "(Default)" -Value "Mountain Goat Source File"
    New-Item -Path "HKCU:\Software\Classes\MountainGoat.File\DefaultIcon" -Force | Out-Null
    Set-ItemProperty -Path "HKCU:\Software\Classes\MountainGoat.File\DefaultIcon" -Name "(Default)" -Value "$icoDest,0"
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public class MgShellNotify {
    [DllImport("shell32.dll")]
    public static extern void SHChangeNotify(int wEventId, int uFlags, IntPtr dwItem1, IntPtr dwItem2);
}
"@ -ErrorAction SilentlyContinue
    try { [MgShellNotify]::SHChangeNotify(0x08000000, 0, [IntPtr]::Zero, [IntPtr]::Zero) } catch {}
}

$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not ($userPath -split ";" | Where-Object { $_ -eq $dest })) {
    $newPath = if ($userPath) { "$userPath;$dest" } else { $dest }
    [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
    Write-Host "Added $dest to User PATH. Reopen your terminal to use 'mg' everywhere."
} else {
    Write-Host "Updated mg.exe and .mg file icon in $dest"
}
