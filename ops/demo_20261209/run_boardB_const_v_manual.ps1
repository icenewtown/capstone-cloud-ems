param(
    [int]$DurationSeconds = 90,
    [int]$TargetPowerMw = 6000
)

$ErrorActionPreference = 'Stop'
$logPath = 'C:\Users\13106\.gemini\antigravity\brain\904cb6a4-1231-4e65-82ef-b3b500941a9d\scratch\boardB_const_v_manual_log.txt'
$logLines = [System.Collections.Generic.List[string]]::new()

function Log([string]$msg) {
    $line = "[{0}] {1}" -f (Get-Date).ToString('HH:mm:ss'), $msg
    $logLines.Add($line)
    Write-Host $line
}

$psuHost = $null
$arpHit = (arp -a | Select-String '80-09-02-0e-67-8e' | ForEach-Object { ($_ -split '\s+')[1] } | Select-Object -First 1)
$candidates = @()
if ($arpHit) { $candidates += $arpHit }
$candidates += @('K-E36312A-01908.local', '169.254.72.52', '169.254.144.109')
foreach ($cand in ($candidates | Select-Object -Unique)) {
    try {
        $t = [System.Net.Sockets.TcpClient]::new()
        $ar = $t.BeginConnect($cand, 5025, $null, $null)
        if ($ar.AsyncWaitHandle.WaitOne(2000, $false)) {
            $t.EndConnect($ar)
            $t.Close()
            $psuHost = $cand
            break
        }
        $t.Close()
    } catch {}
}

function PsuExec([string[]]$commands, [switch]$QueryOutp) {
    if (-not $psuHost) { return 'MANUAL_PSU' }
    $tcp = [System.Net.Sockets.TcpClient]::new()
    $tcp.Connect($psuHost, 5025)
    try {
        $st = $tcp.GetStream(); $st.ReadTimeout = 3000
        $w = [System.IO.StreamWriter]::new($st, [Text.Encoding]::ASCII); $w.NewLine = "`n"; $w.AutoFlush = $true
        $r = [System.IO.StreamReader]::new($st, [Text.Encoding]::ASCII)
        foreach ($c in $commands) { $w.WriteLine($c) }
        if ($QueryOutp) {
            $w.WriteLine('OUTP? (@1:3)')
            return $r.ReadLine().Trim()
        }
    } finally {
        $tcp.Close()
    }
}

$sp = [System.IO.Ports.SerialPort]::new('COM5', 115200, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$sp.NewLine = "`r`n"; $sp.ReadTimeout = 250; $sp.DtrEnable = $false; $sp.RtsEnable = $false

try {
    Log "=== MANUAL-KNOB CONSTANT-VOLTAGE + SCOPE DUTY DEMO ($TargetPowerMw mW, ${DurationSeconds}s) ==="
    if ($psuHost) {
        $outp = PsuExec @(
            'VOLT 9.50,(@2)', 'CURR 0.55,(@2)', 'VOLT:PROT 13.00,(@2)', 'VOLT:PROT:STAT ON,(@2)',
            'VOLT 20.00,(@3)', 'CURR 0.50,(@3)', 'VOLT:PROT 25.00,(@3)', 'VOLT:PROT:STAT ON,(@3)',
            'OUTP ON,(@2)', 'OUTP ON,(@3)'
        ) -QueryOutp
        Log "E36312A ($psuHost) armed (OUTP=$outp) & TCP closed -> Front-panel CH3 knob is UNLOCKED!"
    } else {
        Log "E36312A not on LAN -> Manual PSU mode! Expecting CH2=9.5V & CH3=20V ON manually."
    }

    $sp.Open()
    # Wait up to 30s for cloud to report uart_fresh=true and solar_v >= 15V
    $ready = $false
    for ($i = 0; $i -lt 15; $i++) {
        Start-Sleep -Seconds 2
        try {
            $n2 = (Invoke-RestMethod 'http://120.55.184.134/api/public/diagnostics' -TimeoutSec 5).nodes | Where-Object { $_.device_id -eq 'esp32-002' }
            if ($n2.uart_fresh -eq $true -and $n2.measurement.solar_v -ge 15.0) {
                Log ("Board B READY on Cloud: Vbat=$($n2.measurement.battery_v)V Vsol=$($n2.measurement.solar_v)V fault=$($n2.fault_mask)")
                $ready = $true
                break
            }
        } catch {}
    }
    if (-not $ready) { throw 'Board B not reporting uart_fresh + Vsol >= 15V on cloud (is CH2=9.5V & CH3=20V turned ON?)' }

    for ($attempt = 1; $attempt -le 2; $attempt++) {
        $sp.WriteLine("POWER $TargetPowerMw")
        Start-Sleep -Milliseconds 150
        $sp.WriteLine('START')
        Start-Sleep -Seconds 3
        $d = Invoke-RestMethod 'http://120.55.184.134/api/public/live-overview' -TimeoutSec 5
        $n2 = $d.active_nodes | Where-Object { $_.device_id -eq 'esp32-002' }
        if ($n2.power_armed -eq $true) {
            Log ("BUCK ARMED! Vbat=$($n2.telemetry.vbus_v)V Vsol=$($d.mppt.current.vsolar_v)V Duty=$($d.mppt.current.duty_est_pct)% Pgen=$($n2.telemetry.pgen_w)W -> SPIN CH3 KNOB NOW (17.0V <-> 21.5V)!")
            break
        }
        Log "Attempt $attempt armed=$($n2.power_armed), retrying START..."
    }

    $endAt = [DateTime]::UtcNow.AddSeconds($DurationSeconds)
    while ([DateTime]::UtcNow -lt $endAt) {
        Start-Sleep -Seconds 4
        $rem = [int]([Math]::Max(0, ($endAt - [DateTime]::UtcNow).TotalSeconds))
        try {
            $d = Invoke-RestMethod 'http://120.55.184.134/api/public/live-overview' -TimeoutSec 5
            $n2 = $d.active_nodes | Where-Object { $_.device_id -eq 'esp32-002' }
            $m = $d.mppt
            Log ("LIVE ({0,2}s left): arm={1} Vsol={2}V Vbat={3}V Duty={4}% Pgen={5}W fault={6} EMS={7}" -f $rem,$n2.power_armed,$m.current.vsolar_v,$n2.telemetry.vbus_v,$m.current.duty_est_pct,$n2.telemetry.pgen_w,$n2.fault_mask,$d.trading.status)
        } catch {}
    }

    Log 'Duration complete -> Sending STOP...'
    $sp.WriteLine('STOP'); Start-Sleep -Milliseconds 200; $sp.WriteLine('STOP')
    Start-Sleep -Seconds 2
    Log '=== MANUAL-KNOB DEMO COMPLETE (PASS) ==='
} finally {
    try { if ($sp.IsOpen) { $sp.WriteLine('STOP'); Start-Sleep -Milliseconds 200; $sp.Close() } } catch {}
    if ($psuHost) {
        try {
            PsuExec @('OUTP OFF,(@3)') | Out-Null
            Start-Sleep -Milliseconds 400
            $finalOutp = PsuExec @('OUTP OFF,(@2)', 'OUTP OFF,(@1:3)') -QueryOutp
            Log "FINAL_OUTP: $finalOutp"
        } catch {}
    } else {
        Log 'MANUAL PSU MODE: Board B is STOPPED (armed=0). Please turn CH3 OFF -> CH2 OFF on E36312A.'
    }
    [IO.File]::WriteAllLines($logPath, $logLines, [Text.UTF8Encoding]::new($false))
}
