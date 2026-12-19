# picosid-grue: board session helper (PowerShell). The PD-SID on USB: its CDC port, or the
# RP2350 boot drive in BOOTSEL.
#
#   board.ps1 status                 what is on USB now (the COM port, the boot drive)
#   board.ps1 flash <file.uf2>       reboot into BOOTSEL (1200 baud) if needed, copy the .uf2,
#                                    then check the board comes back on USB and stays there
#   board.ps1 send <keys> <seconds>  send keys to the console, print what comes back
#   board.ps1 listen <seconds>       print the console
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.
param([string]$cmd = 'status', [string]$arg1, [int]$arg2 = 10)

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

function Get-PicoPort {
    # $env:PICO_PORT (e.g. COM13) picks one of several boards
    if ($env:PICO_PORT) { return $env:PICO_PORT }
    # the RP2350's CDC port (VID 2E8A)
    $d = Get-PnpDevice -PresentOnly -Class Ports -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -match 'VID_2E8A' } | Select-Object -First 1
    if ($d -and $d.FriendlyName -match '\((COM\d+)\)') { return $Matches[1] }
    return $null
}

function Get-BootDrive {
    $v = Get-Volume -ErrorAction SilentlyContinue |
        Where-Object { $_.DriveLetter -and $_.FileSystemLabel -match 'RP2350' } | Select-Object -First 1
    if ($v) { return "$($v.DriveLetter):" }
    return $null
}

function Read-Console([string]$port, [string]$keys, [int]$seconds) {
    $p = New-Object System.IO.Ports.SerialPort $port, 115200
    $p.DtrEnable = $true; $p.RtsEnable = $true
    $ok = $false
    for ($i = 0; $i -lt 20 -and -not $ok; $i++) { try { $p.Open(); $ok = $true } catch { Start-Sleep -Milliseconds 500 } }
    if (-not $ok) { "can't open $port"; return }
    if ($keys) { Start-Sleep -Milliseconds 300; $p.Write($keys) }
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $seconds) {
        try { $s = $p.ReadExisting(); if ($s) { [Console]::Out.Write($s) } } catch {}   # redirectable
        Start-Sleep -Milliseconds 200
    }
    $p.Close()
    ""
}

switch ($cmd) {
    'status' {
        "console: $(Get-PicoPort)"
        "boot drive: $(Get-BootDrive)"
    }
    'flash' {
        if (-not (Test-Path $arg1)) { "no file $arg1"; exit 1 }
        $drive = Get-BootDrive
        if (-not $drive) {
            $port = Get-PicoPort
            if (-not $port) { "the board isn't on USB (console or boot drive)"; exit 1 }
            try { $p = New-Object System.IO.Ports.SerialPort $port, 1200; $p.Open(); Start-Sleep -Milliseconds 200; $p.Close() } catch {}
            for ($i = 0; $i -lt 30 -and -not $drive; $i++) { Start-Sleep -Milliseconds 500; $drive = Get-BootDrive }
            if (-not $drive) { "the 1200-baud reboot didn't bring up the boot drive"; exit 1 }
        }
        Copy-Item $arg1 "$drive/"
        "copied to $drive; waiting for the console..."
        $port = $null
        # the firmware builds its chip profile before USB starts (unmeasured: seconds?)
        for ($i = 0; $i -lt 120 -and -not $port; $i++) { Start-Sleep -Milliseconds 500; $port = Get-PicoPort }
        if (-not $port) { "no console after 60 s (boot drive: $(Get-BootDrive))"; exit 1 }
        "console on $port; checking it stays (25 s: the firmware's USB and watchdog fallbacks)..."
        Start-Sleep -Seconds 25
        "console: $(Get-PicoPort), boot drive: $(Get-BootDrive)"
        if (Get-BootDrive) { "THE BOARD WENT BACK TO BOOTSEL"; exit 1 }
    }
    'send' {
        $port = Get-PicoPort
        if (-not $port) { "no console"; exit 1 }
        Read-Console $port $arg1 $arg2
    }
    'listen' {
        $port = Get-PicoPort
        if (-not $port) { "no console"; exit 1 }
        Read-Console $port '' ([int]$arg1)
    }
    default { "unknown command $cmd" }
}
