# Compile le compteur et lance ses tests. Ne copie rien dans VODKA.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force build | Out-Null
$zig = if ($env:ZIG) { $env:ZIG } else { "$PSScriptRoot\..\VI_Ringtones\outils\zig-windows-x86_64-0.13.0\zig.exe" }
$libs = '-luser32 -lgdi32 -lgdiplus'
$flags = 'cc -target x86_64-windows.win10-gnu -O2 -Wall -Wextra -Werror'
$jobs = "$flags -shared src/speedometer.c $libs -o build/VI_Speedometer.dll",
    "$flags tests/test_speedometer.c $libs -o build/test_speedometer.exe" |
    ForEach-Object { $p = Start-Process $zig $_ -NoNewWindow -PassThru; $null = $p.Handle; $p }
$jobs | ForEach-Object { $_.WaitForExit() }
if ($jobs | Where-Object ExitCode -ne 0) { throw 'compilation' }
Move-Item build\VI_Speedometer.dll build\VI_Speedometer.asi -Force
# Les deux moitiés des tests en même temps ; deux copies, donc deux fichiers de réglages.
Copy-Item build\test_speedometer.exe build\test_menu.exe -Force
$tests = 'affichage', 'menu' | ForEach-Object {
    $exe = if ($_ -eq 'menu') { 'build\test_menu.exe' } else { 'build\test_speedometer.exe' }
    $p = Start-Process $exe $_ -NoNewWindow -PassThru -RedirectStandardOutput "build\test-$_.txt"; $null = $p.Handle; $p
}
$tests | ForEach-Object { $_.WaitForExit() }
Get-Content build\test-affichage.txt, build\test-menu.txt
if ($tests | Where-Object ExitCode -ne 0) { throw 'tests' }
# Démarrage avec le vrai code VISE 0.9.1. L'outil attend un plugin Luau : son échec final est normal, seul le démarrage compte.
$vise = "$PSScriptRoot\..\..\Leonida-Atlas\.tools\vise-0.9.1"
if (Test-Path "$vise\vise-mod-test.exe") {
    New-Item -ItemType Directory -Force build\essai\tests | Out-Null
    Set-Content build\essai\tests\vide.test.luau '--'
    $p = Start-Process "$vise\vise-mod-test.exe" "build\essai --lib `"$vise\scripts\lib`" --plugin build\VI_Speedometer.asi --verbose" -NoNewWindow -PassThru -RedirectStandardOutput build\essai.txt -RedirectStandardError build\essai-erreurs.txt
    if (-not $p.WaitForExit(20000)) { $p.Kill(); throw 'VISE : delai depasse' }
    if (-not (Select-String build\essai.txt, build\essai-erreurs.txt -Pattern '\[VI_Speedometer\] .* loaded, End' -Quiet)) { Get-Content build\essai.txt, build\essai-erreurs.txt; throw 'VISE refuse le plugin' }
    'VISE 0.9.1 : plugin accepte'
} else { 'VISE 0.9.1 : NON VERIFIE, outil absent' }
