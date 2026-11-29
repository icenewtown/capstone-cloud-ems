param(
    [ValidateSet('buck', 'boost', 'auto', 'led', 'all')]
    [string]$Profile = 'all'
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$sourceProject = Join-Path $projectRoot 'libersolar.uvprojx'
$uv4 = 'E:\keil5\core\UV4\UV4.exe'
$profiles = if ($Profile -eq 'all') { @('buck', 'boost', 'auto', 'led') } else { @($Profile) }
$modes = @{ buck = 1; boost = 2; auto = 3; led = 1 }

foreach ($name in $profiles) {
    $targetProject = Join-Path $projectRoot ('.mppt-' + $name + '.uvprojx')
    $targetLog = Join-Path $projectRoot ('Listings\mppt-' + $name + '-rebuild.txt')
    $sourceManifest = Join-Path $projectRoot 'STM32CubeMX\Target 1\libersolar.cgen.yml'
    $targetManifest = Join-Path $projectRoot ('STM32CubeMX\Target 1\.mppt-' + $name + '.cgen.yml')
    $outputDirectory = '.\Objects\' + $name + '\'
    $defines = 'MPPT_BOARD_MODE=' + $modes[$name] + ',POWER_STAGE_ARMED=0,BOARD_LINK_UEXT=1,LED_ONLY_DIAGNOSTIC=' + [int]($name -eq 'led')
    $source = [IO.File]::ReadAllText($sourceProject)
    $source = $source.Replace('<Define></Define>', '<Define>' + $defines + '</Define>')
    $source = $source.Replace('<OutputDirectory>.\Objects\</OutputDirectory>',
                              '<OutputDirectory>' + $outputDirectory + '</OutputDirectory>')
    $source = $source.Replace('<OutputName>libersolar</OutputName>',
                              '<OutputName>mppt_' + $name + '</OutputName>')
    if ($name -eq 'led') {
        # The diagnostic deliberately compiles out normal control call sites.
        $source = [regex]::Replace($source,
            '(?s)(<Cads>.*?<MiscControls>)(</MiscControls>)',
            '${1}-Wno-unused-function -Wno-unused-variable${2}')
    }
    [IO.File]::WriteAllText($targetProject, $source, [Text.UTF8Encoding]::new($false))
    [IO.File]::Copy($sourceManifest, $targetManifest, $true)
    New-Item -ItemType Directory -Force -Path (Join-Path $projectRoot ('Objects\' + $name)) | Out-Null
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
        throw "Keil $name rebuild failed or timed out. See $targetLog"
    }
    Write-Output "$name : $($Matches[0])"
}
