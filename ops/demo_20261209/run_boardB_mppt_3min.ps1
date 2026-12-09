$ErrorActionPreference = 'Stop'
$logPath = 'C:\Users\13106\.gemini\antigravity\brain\904cb6a4-1231-4e65-82ef-b3b500941a9d\scratch\boardB_mppt_3min_log.txt'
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

function HoldAndMonitor([string]$tag, [int]$seconds) {
    $elapsed = 0
    while ($elapsed -lt $seconds) {
        $step = [Math]::Min(5, $seconds - $elapsed)
        Start-Sleep -Seconds $step
        $elapsed += $step
        $v2 = [double](PsuQuery 'MEAS:VOLT? (@2)')
        $i2 = [double](PsuQuery 'MEAS:CURR? (@2)')
        $v3 = [double](PsuQuery 'MEAS:VOLT? (@3)')
        $i3 = [double](PsuQuery 'MEAS:CURR? (@3)')
        $pin = $v3 * $i3
        if ($v2 -gt 12.60 -or $i3 -gt 0.65) {
            throw "SAFETY_TRIP[$tag]: V2=$v2 V, I3=$i3 A"
        }
        if ($elapsed -ge $seconds -or ($elapsed % 15 -eq 0)) {
            $cloudNote = ''
            try {
                $d = Invoke-RestMethod -Uri 'http://120.55.184.134/api/public/live-overview' -TimeoutSec 5
                $n2 = $d.active_nodes | Where-Object { $_.device_id -eq 'esp32-002' }
                $m = $d.mppt
                $t = $d.trading
                $cloudNote = " | CLOUD: arm=$($n2.power_armed) Vbat=$($n2.telemetry.vbus_v)V Vsol=$($m.current.vsolar_v)V Duty=$($m.current.duty_est_pct)% Pgen=$($n2.telemetry.pgen_w)W EMS=$($t.status)"
            } catch {}
            Log ("[{0} {1,2}s/{2}s] CH3=({3:F2}V,{4:F3}A Pin={5:F2}W){6}" -f $tag,$elapsed,$seconds,$v3,$i3,$pin,$cloudNote)
        }
    }
}

$sp = [System.IO.Ports.SerialPort]::new('COM5', 115200, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$sp.NewLine = "`n"; $sp.ReadTimeout = 300; $sp.DtrEnable = $false; $sp.RtsEnable = $false

try {
    Log ("=== 3-MIN PURE MPPT DEMO START === PSU: " + (PsuQuery '*IDN?'))
    PsuSend 'VOLT 9.50,(@2)'; PsuSend 'CURR 0.55,(@2)'; PsuSend 'VOLT:PROT 13.00,(@2)'; PsuSend 'VOLT:PROT:STAT ON,(@2)'
    PsuSend 'VOLT 20.00,(@3)'; PsuSend 'CURR 0.30,(@3)'
    PsuSend 'OUTP ON,(@2)'; Start-Sleep -Milliseconds 500
    PsuSend 'OUTP ON,(@3)'
    $sp.Open()
    $dl = [DateTime]::UtcNow.AddSeconds(35)
    $ready = $false
    while ([DateTime]::UtcNow -lt $dl) {
        try {
            $ln = $sp.ReadLine().Trim()
            if ($ln -match 'HW TELEMETRY') { $ready = $true; break }
        } catch [System.TimeoutException] {}
    }
    if (-not $ready) { throw 'Timed out waiting for esp32-002 HW TELEMETRY on COM5' }

    Log '--- [0:00 - 0:08] Safe Standby (0 W) ---'
    HoldAndMonitor 'STANDBY' 8

    Log '--- [0:08 - 0:38] Step 1: Low Irradiance 0.30 A (6.0 W MPP) ---'
    $sp.WriteLine('MPPT'); Start-Sleep -Milliseconds 150; $sp.WriteLine('START')
    HoldAndMonitor 'MPPT_0.30A_1' 30

    Log '--- [0:38 - 1:08] Step 2: Mid Irradiance 0.33 A (6.6 W MPP) ---'
    PsuSend 'CURR 0.33,(@3)'
    HoldAndMonitor 'MPPT_0.33A_1' 30

    Log '--- [1:08 - 1:38] Step 3: High Irradiance 0.38 A (7.6 W MPP) ---'
    PsuSend 'CURR 0.38,(@3)'
    HoldAndMonitor 'MPPT_0.38A_1' 30

    Log '--- [1:38 - 2:08] Step 4: Cloud Shadow -> Low 0.30 A (6.0 W MPP) ---'
    PsuSend 'CURR 0.30,(@3)'
    HoldAndMonitor 'MPPT_0.30A_2' 30

    Log '--- [2:08 - 2:38] Step 5: Cloud Clears -> High 0.38 A (7.6 W MPP) ---'
    PsuSend 'CURR 0.38,(@3)'
    HoldAndMonitor 'MPPT_0.38A_2' 30

    Log '--- [2:38 - 2:55] Step 6: Afternoon Mid 0.33 A (6.6 W MPP) ---'
    PsuSend 'CURR 0.33,(@3)'
    HoldAndMonitor 'MPPT_0.33A_2' 17

    Log '--- [2:55 - 3:00] Clean STOP ---'
    $sp.WriteLine('STOP'); Start-Sleep -Milliseconds 200; $sp.WriteLine('STOP')
    HoldAndMonitor 'POST_STOP' 5
    Log '=== 3-MIN PURE MPPT DEMO COMPLETE (PASS) ==='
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
