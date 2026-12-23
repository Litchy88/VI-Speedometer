# Compile le compteur et lance ses tests. Ne copie rien dans VODKA.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force build | Out-Null
$zig = if ($env:ZIG) { $env:ZIG } else { "$PSScriptRoot\..\Outils\zig-windows-x86_64-0.13.0\zig.exe" }
$libs = '-luser32 -lgdi32 -lgdiplus'
$flags = 'cc -target x86_64-windows.win10-gnu -O2 -Wall -Wextra -Werror'
$jobs = "$flags -shared src/speedometer.c $libs -o build/VI_Speedometer.dll",
    "$flags tests/test_speedometer.c $libs -o build/test_speedometer.exe" |
    ForEach-Object { $p = Start-Process $zig $_ -NoNewWindow -PassThru; $null = $p.Handle; $p }
$jobs | ForEach-Object { $_.WaitForExit() }
if ($jobs | Where-Object ExitCode -ne 0) { throw 'compilation' }
Move-Item build\VI_Speedometer.dll build\VI_Speedometer.asi -Force
# Les trois parties des tests en même temps ; trois copies, donc trois fichiers de réglages.
'menu', 'lien' | ForEach-Object { Copy-Item build\test_speedometer.exe "build\test_$_.exe" -Force }
$tests = 'affichage', 'menu', 'lien' | ForEach-Object {
    $exe = if ($_ -eq 'affichage') { 'build\test_speedometer.exe' } else { "build\test_$_.exe" }
    $p = Start-Process $exe $_ -NoNewWindow -PassThru -RedirectStandardOutput "build\test-$_.txt"; $null = $p.Handle; $p
}
$tests | ForEach-Object { $_.WaitForExit() }
Get-Content build\test-affichage.txt, build\test-menu.txt, build\test-lien.txt
if ($tests | Where-Object ExitCode -ne 0) { throw 'tests' }
# Démarrage avec le vrai code VISE 0.9.1.
$essai = "$PSScriptRoot\..\Outils\essai-vise.ps1"
if (Test-Path $essai) { & $essai build\VI_Speedometer.asi '\[VI_Speedometer\] .* loaded, End' } else { 'VISE 0.9.1 : NON VERIFIE, outil absent' }
