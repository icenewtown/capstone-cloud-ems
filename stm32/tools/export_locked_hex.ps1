param(
    [ValidateSet('buck', 'boost', 'auto', 'led')]
    [string]$Profile = 'buck'
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$fromelf = 'E:\keil5\core\ARM\ARMCLANG\bin\fromelf.exe'
$profileDir = Join-Path $projectRoot ('Objects\' + $Profile)
$axf = Join-Path $profileDir ('mppt_' + $Profile + '.axf')
$hex = Join-Path $profileDir ('mppt_' + $Profile + '_locked_full.hex')

if (-not (Test-Path -LiteralPath $fromelf -PathType Leaf)) {
    throw "Keil fromelf not found: $fromelf"
}
& (Join-Path $PSScriptRoot 'build_locked_profiles.ps1') -Profile $Profile
if (-not (Test-Path -LiteralPath $axf -PathType Leaf)) {
    throw "Keil build did not produce: $axf"
}
& $fromelf --i32 --output $hex $axf
if ($LASTEXITCODE -ne 0) { throw "fromelf failed: $axf" }

# Validate every Intel HEX checksum and all load addresses before offering the
# image for flashing. The vector check also catches an empty or wrong target.
$flashStart = [uint64]0x08000000
$flashEnd = [uint64]0x08030000
$base = [uint64]0
$dataBytes = [uint64]0
$lineNumber = 0
$endSeen = $false
$entryPc = $null
$vector = [byte[]]::new(8)
$vectorSeen = [bool[]]::new(8)
foreach ($line in [IO.File]::ReadLines($hex)) {
    $lineNumber++
    if ($endSeen) { throw "Data after EOF at line $lineNumber" }
    if ($line -notmatch '^:([0-9A-Fa-f]+)$' -or
        (($line.Length - 1) % 2) -ne 0) {
        throw "Invalid Intel HEX syntax at line $lineNumber"
    }
    $record = [byte[]]::new(($line.Length - 1) / 2)
    for ($i = 0; $i -lt $record.Length; $i++) {
        $record[$i] = [Convert]::ToByte($line.Substring(1 + 2 * $i, 2), 16)
    }
    $count = [int]$record[0]
    if ($record.Length -ne $count + 5) {
        throw "Intel HEX length mismatch at line $lineNumber"
    }
    $sum = 0
    foreach ($value in $record) { $sum += [int]$value }
    if (($sum -band 0xff) -ne 0) {
        throw "Intel HEX checksum mismatch at line $lineNumber"
    }
    $offset = ([int]$record[1] -shl 8) -bor [int]$record[2]
    switch ([int]$record[3]) {
        0 {
            $address = $base + [uint64]$offset
            if ($address -lt $flashStart -or
                $address + [uint64]$count -gt $flashEnd) {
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
        1 {
            if ($count -ne 0 -or $offset -ne 0) {
                throw "Invalid EOF at line $lineNumber"
            }
            $endSeen = $true
        }
        4 {
            if ($count -ne 2 -or $offset -ne 0) {
                throw "Invalid extended address at line $lineNumber"
            }
            $base = [uint64]((([int]$record[4] -shl 8) -bor
                               [int]$record[5])) -shl 16
        }
        5 {
            if ($count -ne 4 -or $offset -ne 0) {
                throw "Invalid start address at line $lineNumber"
            }
            $entryPc = ([uint64]$record[4] -shl 24) -bor
                       ([uint64]$record[5] -shl 16) -bor
                       ([uint64]$record[6] -shl 8) -bor [uint64]$record[7]
        }
        default { throw "Unsupported Intel HEX record type at line $lineNumber" }
    }
}
if (-not $endSeen -or $dataBytes -lt 1024 -or
    ($vectorSeen | Where-Object { -not $_ }).Count -ne 0) {
    throw 'Incomplete Intel HEX image or missing vector table'
}
$initialSp = [BitConverter]::ToUInt32($vector, 0)
$resetPc = [BitConverter]::ToUInt32($vector, 4)
if ($initialSp -lt 0x20000000 -or $initialSp -gt 0x20005000 -or
    $resetPc -lt $flashStart -or $resetPc -ge $flashEnd -or
    ($resetPc -band 1) -ne 1 -or
    ($null -ne $entryPc -and
     ($entryPc -lt $flashStart -or $entryPc -ge $flashEnd -or
      ($entryPc -band 1) -ne 1))) {
    throw 'Invalid STM32L072 initial SP or reset vector'
}
$sha256 = (Get-FileHash -LiteralPath $hex -Algorithm SHA256).Hash
Write-Output "profile=$Profile image=$hex data_bytes=$dataBytes sp=0x$($initialSp.ToString('X8')) reset=0x$($resetPc.ToString('X8')) sha256=$sha256"
