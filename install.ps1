$ErrorActionPreference = "Stop"

& "$PSScriptRoot\build.bat"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$dest = Join-Path $env:LOCALAPPDATA "mg"
New-Item -ItemType Directory -Force -Path $dest | Out-Null
Copy-Item -Force "$PSScriptRoot\mg.exe" (Join-Path $dest "mg.exe")

$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not ($userPath -split ";" | Where-Object { $_ -eq $dest })) {
    $newPath = if ($userPath) { "$userPath;$dest" } else { $dest }
    [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
    Write-Host "Added $dest to User PATH. Reopen your terminal to use 'mg' everywhere."
} else {
    Write-Host "Updated mg.exe in $dest"
}
