# ── Set-CorehostDefault.ps1 ───
# Registers corehost as the default console, or restores the previous settings.
#
# Usage:
#   .\scripts\Set-CorehostDefault.ps1 -Install
#   .\scripts\Set-CorehostDefault.ps1 -Install -Window
#   .\scripts\Set-CorehostDefault.ps1 -Uninstall
#
# How it works:
#   Install backs up the current DelegationConsole value, then sets it to the corehost
#   CLSID and registers the COM server. DelegationTerminal is left untouched.
#   With -Window, corehostw.exe is used instead, and the --window argument is appended
#   in the COM registration.
#
#   Uninstall restores DelegationConsole from the backup (or sets it to the WT
#   stable version if there is no backup), and removes the corehost COM server
#   registration.
#
# Notes:
#   - No administrator privileges required (all operations are under HKCU only)

param(
    [Parameter(Mandatory = $true, ParameterSetName = "Install")]
    [switch]$Install,
    [Parameter(Mandatory = $true, ParameterSetName = "Uninstall")]
    [switch]$Uninstall,
    [Parameter(ParameterSetName = "Install")]
    [switch]$Window,
    [Parameter(ParameterSetName = "Install")]
    [string]$CorehostPath = ""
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

# ── Install ──────────────────────────────────────────────────
function Install {
    $exeName = if ($Window) { "corehostw.exe" } else { "corehost.exe" }

    # Determine the exe path
    if (-not $CorehostPath) {
        $scriptDir = Split-Path -Parent $PSScriptRoot
        $candidates = @(
            Join-Path $scriptDir "build\Release\$exeName"
            Join-Path $scriptDir "build\$exeName"
        )
        $CorehostPath = ($candidates | Where-Object { Test-Path $_ } | Select-Object -First 1)
        if (-not $CorehostPath) {
            Write-Host "Error: cannot find $exeName. Please specify the path via the -CorehostPath parameter." -ForegroundColor Red
            exit 1
        }
    }
    if (-not (Test-Path $CorehostPath)) {
        Write-Host "Error: path does not exist: $CorehostPath" -ForegroundColor Red
        exit 1
    }
    $CorehostPath = (Resolve-Path $CorehostPath).Path
    Write-Step "$exeName path: $CorehostPath"

    # Ensure the %%Startup key exists
    if (-not (Test-Path $RegPath)) {
        New-Item -Path $RegPath -Force | Out-Null
        Write-Step "Created registry key: $RegPath"
    }

    # Back up the current DelegationConsole (if it exists and is not corehost itself)
    $current = $null
    try { $current = Get-ItemPropertyValue -Path $RegPath -Name DelegationConsole -ErrorAction Stop } catch {}
    if ($current -and $current -ne $CoreClsid) {
        Set-ItemProperty -Path $RegPath -Name "DelegationConsoleBackup" -Value $current
        Write-Step "Backed up original DelegationConsole → $current"
    } elseif (-not $current) {
        Set-ItemProperty -Path $RegPath -Name "DelegationConsoleBackup" -Value ""
        Write-Step "Backed up original DelegationConsole → (none)"
    } else {
        Write-Step "DelegationConsole is already corehost, skipping backup"
    }

    # Set DelegationConsole = corehost CLSID
    Set-ItemProperty -Path $RegPath -Name "DelegationConsole" -Value $CoreClsid
    Write-Step "DelegationConsole → $CoreClsid (corehost)"

    # Do not modify DelegationTerminal—preserve the user's existing terminal choice

    # Register the COM server (HKCU)
    if (-not (Test-Path $ClsidRoot)) {
        New-Item -Path $ClsidRoot -Force | Out-Null
    }
    Set-ItemProperty -Path $ClsidRoot -Name "(Default)" -Value "Corehost Console Handoff Server"

    if (-not (Test-Path $ClsidLocalServer)) {
        New-Item -Path $ClsidLocalServer -Force | Out-Null
    }

    # Quote the path to prevent splitting when it contains spaces; append --window when -Window is used
    $serverCmd = "`"$CorehostPath`""
    if ($Window) { $serverCmd += " --window" }
    Set-ItemProperty -Path $ClsidLocalServer -Name "(Default)" -Value $serverCmd

    Write-Step "COM server registration complete → HKCU\Software\Classes\CLSID\$CoreClsid"
    Write-Step "LocalServer32 = $serverCmd"

    Write-Host ""
    Write-Host "Installation complete." -ForegroundColor Green
    Write-Host "The next console program you launch will use $exeName." -ForegroundColor Green
    Write-Host "Restore: .\scripts\Set-CorehostDefault.ps1 -UnInstall" -ForegroundColor Gray
}

# ── Uninstall ────────────────────────────────────────────────
function Uninstall {
    if (Test-Path $RegPath) {
        # Restore DelegationConsole from the backup
        $backup = $null
        try { $backup = Get-ItemPropertyValue -Path $RegPath -Name DelegationConsoleBackup -ErrorAction Stop } catch {}

        if ($null -ne $backup -and $backup -ne "") {
            # Restore the backed-up original value
            Set-ItemProperty -Path $RegPath -Name "DelegationConsole" -Value $backup
            Write-Step "DelegationConsole restored → $backup"
        } elseif ($null -ne $backup -and $backup -eq "") {
            # DelegationConsole did not exist before installation; remove the value
            Remove-ItemProperty -Path $RegPath -Name DelegationConsole -ErrorAction SilentlyContinue
            Write-Step "DelegationConsole removed (did not exist before installation)"
        }

        # Clean up the backup value
        Remove-ItemProperty -Path $RegPath -Name DelegationConsoleBackup -ErrorAction SilentlyContinue
    } else {
        Write-Step "Registry key does not exist, skipping"
    }

    # Do not remove DelegationTerminal, it was never modified by Install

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
