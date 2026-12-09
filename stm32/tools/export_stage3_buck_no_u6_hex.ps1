$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$sourceProject = Join-Path $projectRoot 'libersolar.uvprojx'
$uv4 = 'E:\keil5\core\UV4\UV4.exe'
$fromelf = 'E:\keil5\core\ARM\ARMCLANG\bin\fromelf.exe'
$name = 'stage3_buck_no_u6'
$targetProject = Join-Path $projectRoot ('.mppt-' + $name + '.uvprojx')
$targetLog = Join-Path $projectRoot ('Listings\mppt-' + $name + '-rebuild.txt')
$sourceManifest = Join-Path $projectRoot 'STM32CubeMX\Target 1\libersolar.cgen.yml'
$targetManifest = Join-Path $projectRoot ('STM32CubeMX\Target 1\.mppt-' + $name + '.cgen.yml')
$outputDirectory = '.\Objects\' + $name + '\'
$profileDir = Join-Path $projectRoot ('Objects\' + $name)
$axf = Join-Path $profileDir ('mppt_' + $name + '.axf')
$hex = Join-Path $profileDir 'mppt_stage3_buck_fixed_no_u6_uext.hex'

if (-not (Test-Path -LiteralPath $fromelf -PathType Leaf)) {
    throw "Keil fromelf not found: $fromelf"
}

$defines = 'MPPT_BOARD_MODE=1,POWER_STAGE_ARMED=0,BOARD_LINK_UEXT=1,LED_ONLY_DIAGNOSTIC=0,PWM_LOGIC_DIAGNOSTIC=0,STAGE3_BUCK_FIXED_DIAG=2'
$source = [IO.File]::ReadAllText($sourceProject)
$source = $source.Replace('<Define></Define>', '<Define>' + $defines + '</Define>')
$source = $source.Replace('<OutputDirectory>.\Objects\</OutputDirectory>', '<OutputDirectory>' + $outputDirectory + '</OutputDirectory>')
$source = $source.Replace('<OutputName>libersolar</OutputName>', '<OutputName>mppt_' + $name + '</OutputName>')
$source = [regex]::Replace($source,
    '(?s)(<Cads>.*?<MiscControls>)(</MiscControls>)',
    '${1}-Wno-unused-function -Wno-unused-variable${2}')
[IO.File]::WriteAllText($targetProject, $source, [Text.UTF8Encoding]::new($false))
[IO.File]::Copy($sourceManifest, $targetManifest, $true)
New-Item -ItemType Directory -Force -Path $profileDir | Out-Null
if (Test-Path $targetLog) { Remove-Item -LiteralPath $targetLog }

& $uv4 -r $targetProject -t 'Target 1' -o $targetLog
$deadline = [DateTime]::UtcNow.AddSeconds(90)
do {
    Start-Sleep -Milliseconds 500
    $log = ''
    if (Test-Path $targetLog) {
        try { $log = [IO.File]::ReadAllText($targetLog) }
        catch [IO.IOException] { $log = '' }
    }
} until ($log -match 'Build Time Elapsed:' -or [DateTime]::UtcNow -ge $deadline)
if ($log -notmatch '0 Error\(s\), 0 Warning\(s\)\.') {
    Write-Output $log
    throw "Keil $name rebuild failed or timed out. See $targetLog"
}
Write-Output "$name : $($Matches[0])"

if (-not (Test-Path -LiteralPath $axf -PathType Leaf)) {
    throw "Keil build did not produce: $axf"
}
& $fromelf --i32 --output $hex $axf
if ($LASTEXITCODE -ne 0) { throw "fromelf failed: $axf" }

$flashStart = [uint64]0x08000000
$flashEnd = [uint64]0x08030000
$base = [uint64]0
$dataBytes = [uint64]0
$lineNumber = 0
$endSeen = $false
$vector = [byte[]]::new(8)
$vectorSeen = [bool[]]::new(8)
foreach ($line in [IO.File]::ReadLines($hex)) {
    $lineNumber++
    if ($endSeen) { throw "Data after EOF at line $lineNumber" }
    if ($line -notmatch '^:([0-9A-Fa-f]+)$' -or (($line.Length - 1) % 2) -ne 0) {
        throw "Invalid Intel HEX syntax at line $lineNumber"
    }
    $record = [byte[]]::new(($line.Length - 1) / 2)
    for ($i = 0; $i -lt $record.Length; $i++) {
        $record[$i] = [Convert]::ToByte($line.Substring(1 + 2 * $i, 2), 16)
    }
    $count = [int]$record[0]
    if ($record.Length -ne $count + 5) { throw "Intel HEX length mismatch at line $lineNumber" }
    $sum = 0
    foreach ($value in $record) { $sum += [int]$value }
    if (($sum -band 0xff) -ne 0) { throw "Intel HEX checksum mismatch at line $lineNumber" }
    $offset = ([int]$record[1] -shl 8) -bor [int]$record[2]
    switch ([int]$record[3]) {
        0 {
            $address = $base + [uint64]$offset
            if ($address -lt $flashStart -or $address + [uint64]$count -gt $flashEnd) {
                throw "Data outside configured Flash at line $lineNumber"
            }
            $dataBytes += [uint64]$count
            for ($i = 0; $i -lt $count; $i++) {
                $index = $address + [uint64]$i - $flashStart
                if ($index -lt 8) {
                    $vector[[int]$index] = $record[4 + $i]
                    $vectorSeen[[int]$index] = $true
                }
            }
        }
        1 { $endSeen = $true }
        4 { $base = [uint64]((([int]$record[4] -shl 8) -bor [int]$record[5])) -shl 16 }
        5 { }
        default { throw "Unsupported Intel HEX record type at line $lineNumber" }
    }
}
if (-not $endSeen -or $dataBytes -lt 1024 -or ($vectorSeen | Where-Object { -not $_ }).Count -ne 0) {
    throw 'Incomplete Intel HEX image or missing vector table'
}
$initialSp = [BitConverter]::ToUInt32($vector, 0)
$resetPc = [BitConverter]::ToUInt32($vector, 4)
$sha256 = (Get-FileHash -LiteralPath $hex -Algorithm SHA256).Hash
Write-Output "profile=$name image=$hex data_bytes=$dataBytes sp=0x$($initialSp.ToString('X8')) reset=0x$($resetPc.ToString('X8')) sha256=$sha256"
