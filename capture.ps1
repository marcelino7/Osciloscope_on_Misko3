# Waits for the board to send 200 numbers on COM8 and saves them to capture.txt.
# 1. Disconnect the CubeIDE serial console first (only one program can use COM8).
# 2. Run this script.
# 3. Press the RESET button (A1) on the board.
$port = 'COM8'
$count = 200
$timeoutSeconds = 30

$serial = New-Object System.IO.Ports.SerialPort $port, 115200
$serial.ReadTimeout = 1000
$numbers = New-Object System.Collections.Generic.List[string]
try {
    $serial.Open()
    Write-Host "Listening on $port. Press RESET on the board now..."
    $deadline = (Get-Date).AddSeconds($timeoutSeconds)
    while ($numbers.Count -lt $count -and (Get-Date) -lt $deadline) {
        try { $line = $serial.ReadLine().Trim() } catch [System.TimeoutException] { continue }
        if ($line -match '^\d+$') { $numbers.Add($line) }
        else { Write-Host $line }
    }
} finally {
    $serial.Dispose()
}

if ($numbers.Count -ne $count) {
    Write-Host "Only got $($numbers.Count) of $count numbers. Nothing saved."
    exit 1
}
$numbers | Out-File -FilePath (Join-Path $PSScriptRoot 'capture.txt') -Encoding ascii
Write-Host "Saved $count numbers to capture.txt"
