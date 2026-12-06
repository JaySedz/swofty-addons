# Writes build\ver.h (VER_STR "x.y.z", VER_NUM x,y,z,0) from swofty.json's version, for res\version_info.rc.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tools\version_h.ps1 <addon folder> <out file>
param([string]$Root = '.', [string]$Out = 'build\ver.h')
$v = (Get-Content -Raw (Join-Path $Root 'swofty.json') | ConvertFrom-Json).version
$n = (@($v.Split('.')) + @('0', '0', '0'))[0..3] -join ','
Set-Content -Encoding ascii $Out @("#define VER_STR `"$v`"", "#define VER_NUM $n")
