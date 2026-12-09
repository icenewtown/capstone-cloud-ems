$ErrorActionPreference = 'Stop'
$logPath = 'C:\Users\13106\.gemini\antigravity\brain\904cb6a4-1231-4e65-82ef-b3b500941a9d\scratch\boardB_demo_e2e_log.txt'
$logLines = [System.Collections.Generic.List[string]]::new()

function Log([string]$msg) {
    $ts = (Get-Date).ToString('HH:mm:ss.fff')
    $line = "[$ts] $msg"
    $logLines.Add($line)
    Write-Host $line
}

# Connect E36312A SCPI socket
$arpHit = (arp -a | Select-String '80-09-02-0e-67-8e' | ForEach-Object { ($_ -split '\s+')[1] } | Select-Object -First 1)
$tcp = [System.Net.Sockets.TcpClient]::new()
if ($arpHit) { try { $tcp.Connect($arpHit, 5025) } catch { $tcp.Connect('K-E36312A-01908.local', 5025) } } else { $tcp.Connect('K-E36312A-01908.local', 5025) }
$stream = $tcp.GetStream()
$stream.ReadTimeout = 3000
$writer = [System.IO.StreamWriter]::new($stream, [Text.Encoding]::ASCII)
$writer.NewLine = "`n"
$writer.AutoFlush = $true
$reader = [System.IO.StreamReader]::new($stream, [Text.Encoding]::ASCII)

function PsuSend([string]$cmd) { $writer.WriteLine($cmd) }
function PsuQuery([string]$cmd) { $writer.WriteLine($cmd); return $reader.ReadLine().Trim() }

function ReadPsuState([string]$tag) {
    $v2 = [double](PsuQuery 'MEAS:VOLT? (@2)')
    $i2 = [double](PsuQuery 'MEAS:CURR? (@2)')
    $v3 = [double](PsuQuery 'MEAS:VOLT? (@3)')
    $i3 = [double](PsuQuery 'MEAS:CURR? (@3)')
    $pin = $v3 * $i3
    $pload = ($v2 * $v2) / 20.87
    $pnet = $pload - ($v2 * [Math]::Max($i2, 0.0))
    $eta = if ($pin -gt 0.5) { ($pnet / $pin) * 100.0 } else { 0.0 }
    Log ("PSU[$tag] CH2=({0:F3}V,{1:F4}A) CH3=({2:F3}V,{3:F4}A) Pin={4:F2}W Pload={5:F2}W Pbuck={6:F2}W eff={7:F1}%" -f $v2,$i2,$v3,$i3,$pin,$pload,$pnet,$eta)
    if ($v2 -gt 12.60 -or $i3 -gt 0.65) {
        throw "SAFETY_TRIP: V2=$v2 V, I3=$i3 A"
    }
    return @{ V2=$v2; I2=$i2; V3=$v3; I3=$i3; Pin=$pin; Pload=$pload; Pbuck=$pnet; Eff=$eta }
}

function CheckCloud([string]$tag) {
    try {
        $d = Invoke-RestMethod -Uri 'http://120.55.184.134/api/public/live-overview' -TimeoutSec 8
        $n2 = $d.active_nodes | Where-Object { $_.device_id -eq 'esp32-002' }
        $t = $d.trading
        $m = $d.mppt
        $trades = ($t.trades | ConvertTo-Json -Compress)
        Log ("CLOUD[$tag] esp32-002=(armed=$($n2.power_armed) fault=$($n2.fault_mask) Vbat=$($n2.telemetry.vbus_v)V Vsol=$($m.current.vsolar_v)V Duty=$($m.current.duty_est_pct)% Pgen=$($n2.telemetry.pgen_w)W pvPts=$($m.live_pv_points.Count)) | EMS=($($t.status) trades=$trades)")
    } catch {
        Log "CLOUD[$tag] query err: $($_.Exception.Message)"
    }
}

# Open COM5 once and keep open for the entire sequence
$sp = [System.IO.Ports.SerialPort]::new('COM5', 115200, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$sp.NewLine = "`n"
$sp.ReadTimeout = 250
$sp.DtrEnable = $false
$sp.RtsEnable = $false

function DrainCom([double]$seconds, [string]$stopPattern = '') {
    $dl = [DateTime]::UtcNow.AddSeconds($seconds)
    $matched = $false
    while ([DateTime]::UtcNow -lt $dl) {
        try {
            $ln = $sp.ReadLine().Trim()
            if ($ln -ne '') {
                Log "COM5: $ln"
                if ($stopPattern -ne '' -and $ln -match $stopPattern) {
                    $matched = $true
                    break
                }
            }
        } catch [System.TimeoutException] {
        }
    }
    return $matched
}

try {
    Log ("E36312A IDN: " + (PsuQuery '*IDN?'))
    # Ensure CH2=9.50V (keeps Vbus > 9.0V EMS normal and I_CH2=0A across 4.5-7W!) and CH3=20.00V/0.50A
    PsuSend 'VOLT 9.50,(@2)'
    PsuSend 'CURR 0.55,(@2)'
    PsuSend 'VOLT:PROT 13.00,(@2)'
    PsuSend 'VOLT:PROT:STAT ON,(@2)'
    PsuSend 'VOLT 20.00,(@3)'
    PsuSend 'CURR 0.50,(@3)'
    PsuSend 'OUTP ON,(@2)'
    PsuSend 'OUTP ON,(@3)'
    Start-Sleep -Milliseconds 800
    ReadPsuState 'PRE_IDLE' | Out-Null

    Log 'Opening COM5 (esp32-002 bridge)...'
    $sp.Open()
    $ready = DrainCom 35.0 'HW TELEMETRY'
    if (-not $ready) { throw 'Timed out waiting for esp32-002 HW TELEMETRY on COM5' }

    # === PHASE 1: CONSTANT POWER 6.0 W + LINE REGULATION 20V -> 18V -> 21V ===
    Log '=== PHASE 1: POWER 6000 (6.0 W Closed-Loop) + CH3 20V -> 18V -> 21V ==='
    $sp.WriteLine('POWER 6000')
    Start-Sleep -Milliseconds 150
    $sp.WriteLine('START')
    DrainCom 6.0 | Out-Null
    ReadPsuState 'P6W_20V' | Out-Null
    CheckCloud 'P6W_20V'

    Log 'Sweeping CH3 -> 18.00 V...'
    PsuSend 'VOLT 18.00,(@3)'
    DrainCom 6.0 | Out-Null
    ReadPsuState 'P6W_18V' | Out-Null
    CheckCloud 'P6W_18V'

    Log 'Sweeping CH3 smoothly -> 19 -> 20 -> 21.00 V...'
    foreach ($vstep in @(19.0, 20.0, 21.0)) {
        PsuSend ("VOLT {0:F2},(@3)" -f $vstep)
        DrainCom 1.5 | Out-Null
    }
    DrainCom 4.5 | Out-Null
    ReadPsuState 'P6W_21V' | Out-Null
    CheckCloud 'P6W_21V'

    # === PHASE 2: CV/CC KNEE P&O MPPT ===
    Log '=== PHASE 2: MPPT CV/CC Knee P&O (CH3 20V: 0.33A -> 0.38A -> 0.30A) ==='
    PsuSend 'VOLT 20.00,(@3)'
    PsuSend 'CURR 0.33,(@3)'
    $sp.WriteLine('MPPT')
    DrainCom 6.5 | Out-Null
    ReadPsuState 'MPPT_0.33A' | Out-Null
    CheckCloud 'MPPT_0.33A'

    Log 'Stepping irradiance UP: CH3 I_lim -> 0.38 A...'
    PsuSend 'CURR 0.38,(@3)'
    DrainCom 6.5 | Out-Null
    ReadPsuState 'MPPT_0.38A' | Out-Null
    CheckCloud 'MPPT_0.38A'

    Log 'Stepping irradiance DOWN: CH3 I_lim -> 0.30 A...'
    PsuSend 'CURR 0.30,(@3)'
    DrainCom 6.5 | Out-Null
    ReadPsuState 'MPPT_0.30A' | Out-Null
    CheckCloud 'MPPT_0.30A'

    # === PHASE 3: CLEAN STOP ===
    Log '=== PHASE 3: STOP + REVERSE POWER-OFF ==='
    $sp.WriteLine('STOP')
    Start-Sleep -Milliseconds 200
    $sp.WriteLine('STOP')
    DrainCom 2.5 | Out-Null
    ReadPsuState 'POST_STOP' | Out-Null
    CheckCloud 'POST_STOP'
    Log 'DEMO_E2E_ALL_PASS'
}
catch {
    Log "EXCEPTION: $($_.Exception.Message)"
    throw
}
finally {
    try { if ($sp.IsOpen) { $sp.WriteLine('STOP'); Start-Sleep -Milliseconds 200; $sp.Close() } } catch {}
    try {
        PsuSend 'OUTP OFF,(@3)'
        Start-Sleep -Milliseconds 400
        PsuSend 'OUTP OFF,(@2)'
        Start-Sleep -Milliseconds 200
        PsuSend 'OUTP OFF,(@1:3)'
        Log ("FINAL_PSU_OUTP: " + (PsuQuery 'OUTP? (@1:3)'))
        $tcp.Close()
    } catch {}
    [IO.File]::WriteAllLines($logPath, $logLines, [Text.UTF8Encoding]::new($false))
}
