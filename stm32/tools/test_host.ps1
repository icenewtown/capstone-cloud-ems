param(
    [string]$Compiler = 'C:\MinGW\x86_64-15.2.0-release-win32-seh-msvcrt-rt_v13-rev0\mingw64\bin\gcc.exe'
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$binary = Join-Path $projectRoot 'tests\test_core.exe'
$sources = @(
    'App\Src\mppt_core.c',
    'App\Src\mppt_profile.c',
    'App\Src\mppt_storage.c',
    'App\Src\mppt_protocol.c',
    'App\Src\mppt_sensor.c',
    'App\Src\mppt_esp_link.c',
    'tests\test_core.c'
) | ForEach-Object { Join-Path $projectRoot $_ }

if (-not (Test-Path -LiteralPath $Compiler)) {
    throw "Host C compiler not found: $Compiler"
}
& $Compiler -std=c11 -Wall -Wextra -Werror -pedantic -I (Join-Path $projectRoot 'App\Inc') $sources -o $binary
if ($LASTEXITCODE -ne 0) { throw 'Host tests did not compile.' }
& $binary
if ($LASTEXITCODE -ne 0) { throw 'Host tests failed.' }
