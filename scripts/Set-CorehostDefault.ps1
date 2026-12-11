# ── Set-CoreHostDefault.ps1 ───
# Registers corehost as the default console, or restores the previous settings.
#
# Usage:
#   .\scripts\Set-CoreHostDefault.ps1 -Install
#   .\scripts\Set-CoreHostDefault.ps1 -Install -Window
#   .\scripts\Set-CoreHostDefault.ps1 -Uninstall
#
# How it works:
#   Install backs up the current DelegationConsole value, then sets it to the corehost
#   CLSID and registers the COM server. DelegationTerminal is left untouched, unless
#   -Window is specified—in which case corehostw.exe is used and DelegationTerminal is
#   also backed up and set to the corehost CLSID. With -Window, the --window argument
#   is appended in the COM registration.
#
#   Without -Window, Install requires an existing DelegationTerminal (it will not
#   create one); if it is missing, Install refuses to run.
#
#   Uninstall restores DelegationConsole (and DelegationTerminal, if it was set by
#   Install) from the backup, or removes the value if it did not exist before
#   installation, and removes the corehost COM server registration.
#
# Notes:
#   - No administrator privileges required (all operations are under HKCU only)
#   - A value is only backed up if it currently exists and is not already corehost.
#     Missing or already-corehost values are not backed up.

param(
    [Parameter(Mandatory = $true, ParameterSetName = "Install")]
    [switch]$Install,
    [Parameter(Mandatory = $true, ParameterSetName = "Uninstall")]
    [switch]$Uninstall,
    [Parameter(ParameterSetName = "Install")]
    [switch]$Window,
    [Parameter(ParameterSetName = "Install")]
    [string]$CoreHostPath = ""
)

# ── Constants ────────────────────────────────────────────────
$CoreClsid = "{47A3A1A0-2D3C-4F5E-8B1A-9C3D4E5F6A7B}"
$WtConsoleClsid = "{2EACA947-7F5F-4CFA-BA87-8F7FBEEFBEE9}"

$RegPath = "HKCU:\Console\%%Startup"
$ClsidRoot = "HKCU:\Software\Classes\CLSID\$CoreClsid"
$ClsidLocalServer = "$ClsidRoot\LocalServer32"

function Write-Step {
    Write-Host "[$((Get-Date).ToString('HH:mm:ss'))] $($args[0])" -ForegroundColor Cyan
}

# Back up a registry value only if it exists and is not already corehost.
function Backup-RegValue {
    param(
        [string]$Path,
        [string]$ValueName,
        [string]$BackupName,
        [string]$Clsid
    )
    $current = $null
    try { $current = Get-ItemPropertyValue -Path $Path -Name $ValueName -ErrorAction Stop } catch {}
    if ($current -and $current -ne $Clsid) {
        Set-ItemProperty -Path $Path -Name $BackupName -Value $current
        Write-Step "Backed up original $ValueName → $current"
    } elseif (-not $current) {
        Write-Step "$ValueName does not exist, skipping backup"
    } else {
        Write-Step "$ValueName is already corehost, skipping backup"
    }
}

# Restore a registry value from its backup, or remove it if it did not exist
# before installation (only when it is still pointing at corehost).
function Restore-RegValue {
    param(
        [string]$Path,
        [string]$ValueName,
        [string]$BackupName,
        [string]$Clsid
    )
    $backup = $null
    $hasBackup = $false
    try {
        $backup = Get-ItemPropertyValue -Path $Path -Name $BackupName -ErrorAction Stop
        $hasBackup = $true
    } catch {}

    if ($hasBackup -and $backup -ne "") {
        Set-ItemProperty -Path $Path -Name $ValueName -Value $backup
        Write-Step "$ValueName restored → $backup"
    } else {
        $current = $null
        try { $current = Get-ItemPropertyValue -Path $Path -Name $ValueName -ErrorAction Stop } catch {}
        if ($current -eq $Clsid) {
            Remove-ItemProperty -Path $Path -Name $ValueName -ErrorAction SilentlyContinue
            Write-Step "$ValueName removed (original value did not exist)"
        } else {
            Write-Step "$ValueName unchanged (no backup, not corehost)"
        }
    }

    Remove-ItemProperty -Path $Path -Name $BackupName -ErrorAction SilentlyContinue
}

# ── Install ──────────────────────────────────────────────────
function Install {
    $exeName = if ($Window) { "corehostw.exe" } else { "corehost.exe" }

    # Determine the exe path
    if (-not $CoreHostPath) {
        $scriptDir = Split-Path -Parent $PSScriptRoot
        $candidates = @(
            Join-Path $scriptDir "build\Release\$exeName"
            Join-Path $scriptDir "build\$exeName"
        )
        $CoreHostPath = ($candidates | Where-Object { Test-Path $_ } | Select-Object -First 1)
        if (-not $CoreHostPath) {
            Write-Host "Error: cannot find $exeName. Please specify the path via the -CoreHostPath parameter." -ForegroundColor Red
            exit 1
        }
    }
    if (-not (Test-Path $CoreHostPath)) {
        Write-Host "Error: path does not exist: $CoreHostPath" -ForegroundColor Red
        exit 1
    }
    $CoreHostPath = (Resolve-Path $CoreHostPath).Path
    Write-Step "$exeName path: $CoreHostPath"

    # Without -Window, DelegationTerminal must already exist: we do not create it,
    # and installing without a terminal to hand off to would be useless. Refuse.
    if (-not $Window) {
        $existingTerminal = $null
        if (Test-Path $RegPath) {
            try { $existingTerminal = Get-ItemPropertyValue -Path $RegPath -Name DelegationTerminal -ErrorAction Stop } catch {}
        }
        if (-not $existingTerminal) {
            Write-Host "Error: DelegationTerminal does not exist under $RegPath." -ForegroundColor Red
            Write-Host "Install without -Window requires an existing DelegationTerminal (the terminal to hand off to)." -ForegroundColor Red
            Write-Host "Configure a default terminal first, or run with -Window to have it set automatically." -ForegroundColor Red
            exit 1
        }
        Write-Step "Existing DelegationTerminal found: $existingTerminal"
    }

    # Ensure the %%Startup key exists
    if (-not (Test-Path $RegPath)) {
        New-Item -Path $RegPath -Force | Out-Null
        Write-Step "Created registry key: $RegPath"
    }

    # DelegationConsole: back up (if needed) and set to corehost
    Backup-RegValue -Path $RegPath -ValueName "DelegationConsole" -BackupName "DelegationConsoleBackup" -Clsid $CoreClsid
    Set-ItemProperty -Path $RegPath -Name "DelegationConsole" -Value $CoreClsid
    Write-Step "DelegationConsole → $CoreClsid (corehost)"

    # DelegationTerminal: only touched when -Window is used
    if ($Window) {
        Backup-RegValue -Path $RegPath -ValueName "DelegationTerminal" -BackupName "DelegationTerminalBackup" -Clsid $CoreClsid
        Set-ItemProperty -Path $RegPath -Name "DelegationTerminal" -Value $CoreClsid
        Write-Step "DelegationTerminal → $CoreClsid (corehost, -Window)"
    } else {
        Write-Step "DelegationTerminal left untouched (no -Window)"
    }

    # Register the COM server (HKCU)
    if (-not (Test-Path $ClsidRoot)) {
        New-Item -Path $ClsidRoot -Force | Out-Null
    }
    Set-ItemProperty -Path $ClsidRoot -Name "(Default)" -Value "CoreHost Console Handoff Server"

    if (-not (Test-Path $ClsidLocalServer)) {
        New-Item -Path $ClsidLocalServer -Force | Out-Null
    }

    # Quote the path to prevent splitting when it contains spaces; append --window when -Window is used
    $serverCmd = "`"$CoreHostPath`""
    if ($Window) { $serverCmd += " --window" }
    Set-ItemProperty -Path $ClsidLocalServer -Name "(Default)" -Value $serverCmd

    Write-Step "COM server registration complete → HKCU\Software\Classes\CLSID\$CoreClsid"
    Write-Step "LocalServer32 = $serverCmd"

    Write-Host ""
    Write-Host "Installation complete." -ForegroundColor Green
    Write-Host "The next console program you launch will use $exeName." -ForegroundColor Green
    Write-Host "Restore: .\scripts\Set-CoreHostDefault.ps1 -UnInstall" -ForegroundColor Gray
}

# ── Uninstall ────────────────────────────────────────────────
function Uninstall {
    if (Test-Path $RegPath) {
        # Restore DelegationConsole and DelegationTerminal
        Restore-RegValue -Path $RegPath -ValueName "DelegationConsole" -BackupName "DelegationConsoleBackup" -Clsid $CoreClsid
        Restore-RegValue -Path $RegPath -ValueName "DelegationTerminal" -BackupName "DelegationTerminalBackup" -Clsid $CoreClsid
    } else {
        Write-Step "Registry key does not exist, skipping"
    }

    # Remove the corehost CLSID registration
    if (Test-Path $ClsidRoot) {
        Remove-Item -Path $ClsidRoot -Recurse -Force
        Write-Step "Removed COM server registration: HKCU\Software\Classes\CLSID\$CoreClsid"
    } else {
        Write-Step "COM server not registered, skipping"
    }

    Write-Host ""
    Write-Host "Uninstallation complete." -ForegroundColor Green
    Write-Host "The default console has been restored." -ForegroundColor Green
}

# ── Entry point ──────────────────────────────────────────────
if ($Install) {
    Install
} elseif ($Uninstall) {
    Uninstall
}