# Called by update_flash.bat and release.ps1 before building.
# ESP-IDF reads sdkconfig.defaults only when it makes a new sdkconfig. When sdkconfig.defaults has changed since
# (it came newer with a git pull), the old sdkconfig is removed so the build makes a fresh one from the defaults.
$root = Split-Path -Parent $PSScriptRoot
$cfg = Join-Path $root "sdkconfig"
$def = Join-Path $root "sdkconfig.defaults"
if ((Test-Path $cfg) -and (Test-Path $def) -and ((Get-Item $def).LastWriteTime -gt (Get-Item $cfg).LastWriteTime)) {
    Remove-Item -Force $cfg
    Write-Host "sdkconfig.defaults changed: making a fresh sdkconfig from it." -ForegroundColor Yellow
}
