# 本机每天跑一次：核查版本 + 重建离线版
# 用法：powershell -ExecutionPolicy Bypass -File site\tools\daily.ps1
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location (Join-Path $root "site")

Write-Host "[daily] $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') 开始核查"
python tools\update_versions.py
python tools\check_links.py
python tools\build_offline.py
Write-Host "[daily] 完成，离线版：$(Join-Path $root 'site\offline.html')"