param(
    [string]$Port = 'COM5',
    [int]$Baud = 115200,
    [string]$Command = '',
    [int]$ListenSeconds = 8
)
$sp = [System.IO.Ports.SerialPort]::new($Port, $Baud, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$sp.NewLine = "`r`n"
$sp.ReadTimeout = 500
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.Open()
try {
    Start-Sleep -Milliseconds 300
    if ($Command -ne '') {
        $sp.WriteLine($Command)
        Write-Host "[TX $Port] $Command"
    }
    $deadline = [DateTime]::UtcNow.AddSeconds($ListenSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        try {
            $line = $sp.ReadLine()
            Write-Host $line
        } catch [System.TimeoutException] {
        }
    }
} finally {
    if ($sp.IsOpen) { $sp.Close() }
}
