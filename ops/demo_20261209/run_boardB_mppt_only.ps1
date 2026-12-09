$ErrorActionPreference = 'Stop'
$logPath = 'C:\Users\13106\.gemini\antigravity\brain\904cb6a4-1231-4e65-82ef-b3b500941a9d\scratch\boardB_mppt_1hz_verify_log.txt'
$logLines = [System.Collections.Generic.List[string]]::new()
function Log([string]$msg) {
    $line = "[{0}] {1}" -f (Get-Date).ToString('HH:mm:ss'), $msg
    $logLines.Add($line)
    Write-Host $line
}

$arpHit = (arp -a | Select-String '80-09-02-0e-67-8e' | ForEach-Object { ($_ -split '\s+')[1] } | Select-Object -First 1)
$tcp = [System.Net.Sockets.TcpClient]::new()
if ($arpHit) { try { $tcp.Connect($arpHit, 5025) } catch { $tcp.Connect('K-E36312A-01908.local', 5025) } } else { $tcp.Connect('K-E36312A-01908.local', 5025) }
$stream = $tcp.GetStream(); $stream.ReadTimeout = 3000
$writer = [System.IO.StreamWriter]::new($stream, [Text.Encoding]::ASCII); $writer.NewLine = "`n"; $writer.AutoFlush = $true
$reader = [System.IO.StreamReader]::new($stream, [Text.Encoding]::ASCII)
function PsuSend([string]$c) { $writer.WriteLine($c) }
function PsuQuery([string]$c) { $writer.WriteLine($c); return $reader.ReadLine().Trim() }

function CheckPoint([string]$tag) {
    $v2 = [double](PsuQuery 'MEAS:VOLT? (@2)')
    $i2 = [double](PsuQuery 'MEAS:CURR? (@2)')
    $v3 = [double](PsuQuery 'MEAS:VOLT? (@3)')
    $i3 = [double](PsuQuery 'MEAS:CURR? (@3)')
    $pin = $v3 * $i3
    if ($v2 -gt 12.60 -or $i3 -gt 0.65) { throw "SAFETY_TRIP V2=$v2 I3=$i3" }
    $d = Invoke-RestMethod -Uri 'http://120.55.184.134/api/public/live-overview' -TimeoutSec 6
    $n2 = $d.active_nodes | Where-Object { $_.device_id -eq 'esp32-002' }
    $m = $d.mppt; $t = $d.trading
    Log ("[{0}] CH3=({1:F2}V,{2:F3}A Pin={3:F2}W) | CLOUD: arm={4} Vbat={5}V Vsol={6}V Duty={7}% Pgen={8}W EMS={9}" -f $tag,$v3,$i3,$pin,$n2.power_armed,$n2.telemetry.vbus_v,$m.current.vsolar_v,$m.current.duty_est_pct,$n2.telemetry.pgen_w,$t.status)
}

$sp = [System.IO.Ports.SerialPort]::new('COM5', 115200, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$sp.NewLine = "`n"; $sp.ReadTimeout = 300; $sp.DtrEnable = $false; $sp.RtsEnable = $false

try {
    # Power on Board B first so STM32 UART2 is already streaming when ESP32 boots
    PsuSend 'VOLT 9.50,(@2)'; PsuSend 'CURR 0.55,(@2)'; PsuSend 'VOLT:PROT 13.00,(@2)'; PsuSend 'VOLT:PROT:STAT ON,(@2)'
    PsuSend 'VOLT 20.00,(@3)'; PsuSend 'CURR 0.30,(@3)'
    PsuSend 'OUTP ON,(@2)'; Start-Sleep -Milliseconds 500
    PsuSend 'OUTP ON,(@3)'

    # Open COM5 and wait deterministically for MQTT connected + HW TELEMETRY
    $sp.Open()
    $dl = [DateTime]::UtcNow.AddSeconds(35)
    $ready = $false
    while ([DateTime]::UtcNow -lt $dl) {
        try {
            $ln = $sp.ReadLine().Trim()
            if ($ln -match 'WiFi connected|NTP sync|MQTT connected|HW TELEMETRY|TX->STM32') { Log "COM5: $ln" }
            if ($ln -match 'HW TELEMETRY') { $ready = $true; break }
        } catch [System.TimeoutException] {}
    }
    if (-not $ready) { throw 'Timed out waiting for esp32-002 HW TELEMETRY on COM5' }
    CheckPoint 'IDLE_0.30A'

    $sp.WriteLine('MPPT'); Start-Sleep -Milliseconds 150; $sp.WriteLine('START')

    Start-Sleep -Seconds 3; CheckPoint 'STEP1_0.30A_T3s'
    Start-Sleep -Seconds 7; CheckPoint 'STEP1_0.30A_T10s'

    PsuSend 'CURR 0.33,(@3)'
    Start-Sleep -Seconds 10; CheckPoint 'STEP2_0.33A'

    PsuSend 'CURR 0.38,(@3)'
    Start-Sleep -Seconds 10; CheckPoint 'STEP3_0.38A'

    PsuSend 'CURR 0.30,(@3)'
    Start-Sleep -Seconds 10; CheckPoint 'STEP4_0.30A'

    $sp.WriteLine('STOP'); Start-Sleep -Milliseconds 200; $sp.WriteLine('STOP')
    Start-Sleep -Seconds 3; CheckPoint 'POST_STOP'
    Log 'SYNC_1HZ_MPPT_VERIFY_PASS'
} finally {
    try { if ($sp.IsOpen) { $sp.WriteLine('STOP'); Start-Sleep -Milliseconds 200; $sp.Close() } } catch {}
    try {
        PsuSend 'OUTP OFF,(@3)'; Start-Sleep -Milliseconds 400
        PsuSend 'OUTP OFF,(@2)'; Start-Sleep -Milliseconds 200
        PsuSend 'OUTP OFF,(@1:3)'
        Log ("FINAL_OUTP: " + (PsuQuery 'OUTP? (@1:3)'))
        $tcp.Close()
    } catch {}
    [IO.File]::WriteAllLines($logPath, $logLines, [Text.UTF8Encoding]::new($false))
}
