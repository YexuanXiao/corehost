[CmdletBinding()]
param(
    [string] $CoreHostW      = (Join-Path (Get-Location).Path 'corehostw.exe'),
    [string] $ChConfig       = (Join-Path (Get-Location).Path 'chconfig.exe'),
    [string] $OutputDirectory = (Get-Location).Path
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$languages = @(
    'simplified_chinese',
    'traditional_chinese',
    'english',
    'japanese',
    'korean',
    'german',
    'french',
    'spanish',
    'italian',
    'portuguese',
    'brazilian_portuguese',
    'russian',
    'polish',
    'turkish',
    'dutch',
    'hindi',
    'bengali',
    'arabic',
    'urdu',
    'indonesian',
    'vietnamese',
    'marathi',
    'telugu',
    'tamil',
    'gujarati',
    'punjabi',
    'persian',
    'pashto',
    'hausa',
    'swahili',
    'thai',
    'malay',
    'filipino'
)

$CoreHostW       = [System.IO.Path]::GetFullPath($CoreHostW)
$ChConfig        = [System.IO.Path]::GetFullPath($ChConfig)
$OutputDirectory = [System.IO.Path]::GetFullPath($OutputDirectory)

if (-not (Test-Path -LiteralPath $CoreHostW -PathType Leaf))
{
    throw "corehostw.exe not found: $CoreHostW"
}
if (-not (Test-Path -LiteralPath $ChConfig -PathType Leaf))
{
    throw "chconfig.exe not found: $ChConfig"
}

Add-Type -AssemblyName System.Drawing
if (-not ('CoreHostCaptureNative' -as [type]))
{
    Add-Type @'
using System;
using System.Runtime.InteropServices;

public static class CoreHostCaptureNative
{
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [DllImport("user32.dll")]
    public static extern bool SetProcessDPIAware();

    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr hWnd);

    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);

    [DllImport("user32.dll")]
    public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
}
'@
}
[CoreHostCaptureNative]::SetProcessDPIAware() | Out-Null

function Set-Language([string] $language)
{
    New-Item -Path 'HKCU:\Software\CoreHost' -Force | Out-Null
    New-ItemProperty -Path 'HKCU:\Software\CoreHost' -Name 'localization.language' -Value $language `
        -PropertyType String -Force | Out-Null
}

function Capture-Window([IntPtr] $handle, [string] $path)
{
    $rect = [CoreHostCaptureNative+RECT]::new()
    if (-not [CoreHostCaptureNative]::GetWindowRect($handle, [ref]$rect))
    {
        throw "GetWindowRect failed"
    }

    $width  = $rect.Right - $rect.Left
    $height = $rect.Bottom - $rect.Top
    if ($width -le 0 -or $height -le 0)
    {
        throw "invalid window size: ${width}x${height}"
    }

    $bitmap = $null
    $graphics = $null
    try
    {
        $bitmap = [System.Drawing.Bitmap]::new($width, $height)
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
        $bitmap.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    }
    finally
    {
        if ($null -ne $graphics)
        {
            $graphics.Dispose()
        }
        if ($null -ne $bitmap)
        {
            $bitmap.Dispose()
        }
    }
}

$keyPath = 'HKCU:\Software\CoreHost'
$key = Get-Item -LiteralPath $keyPath -ErrorAction SilentlyContinue
$keyExisted = $null -ne $key
$hadLanguage = $false
$originalLanguage = $null
$originalKind = $null
if ($keyExisted)
{
    $hadLanguage = $key.GetValueNames() -contains 'localization.language'
    if ($hadLanguage)
    {
        $originalLanguage = $key.GetValue('localization.language', $null, 'DoNotExpandEnvironmentNames')
        $originalKind = [string] $key.GetValueKind('localization.language')
    }
}

$shell = New-Object -ComObject WScript.Shell
$failed = [System.Collections.Generic.List[string]]::new()
if (-not (Test-Path -LiteralPath $OutputDirectory -PathType Container))
{
    New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
}

try
{
    foreach ($language in $languages)
    {
        Set-Language $language
        $process = $null
        try
        {
            $arguments = '"{0}" --welcome' -f $ChConfig
            $process = Start-Process -FilePath $CoreHostW -ArgumentList $arguments -PassThru

            $deadline = (Get-Date).AddSeconds(20)
            while ((Get-Date) -lt $deadline)
            {
                Start-Sleep -Milliseconds 100
                $process.Refresh()
                if ($process.HasExited)
                {
                    throw "corehostw exited before its window appeared"
                }
                if ($process.MainWindowHandle -ne [IntPtr]::Zero)
                {
                    break
                }
            }

            $handle = $process.MainWindowHandle
            if ($handle -eq [IntPtr]::Zero)
            {
                throw "corehostw window did not appear"
            }

            $shell.AppActivate($process.Id) | Out-Null
            [CoreHostCaptureNative]::ShowWindow($handle, 9) | Out-Null
            [CoreHostCaptureNative]::SetForegroundWindow($handle) | Out-Null
            Start-Sleep -Milliseconds 2000

            $outputPath = Join-Path $OutputDirectory ("{0}.png" -f $language)
            Remove-Item -LiteralPath $outputPath -Force -ErrorAction SilentlyContinue
            Capture-Window -handle $handle -path $outputPath

            [CoreHostCaptureNative]::SetForegroundWindow($handle) | Out-Null
            Start-Sleep -Milliseconds 100
            [CoreHostCaptureNative]::keybd_event(0x20, 0, 0, [UIntPtr]::Zero)
            [CoreHostCaptureNative]::keybd_event(0x20, 0, 2, [UIntPtr]::Zero)
            Start-Sleep -Milliseconds 300

            Write-Host ("Captured {0} -> {1}" -f $language, $outputPath)
        }
        catch
        {
            $failed.Add($language)
            Write-Warning ("Failed to capture {0}: {1}" -f $language, $_.Exception.Message)
        }
        finally
        {
            if ($null -ne $process)
            {
                if (-not $process.HasExited)
                {
                    Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
                }
                $process.Dispose()
            }
        }
    }
}
finally
{
    if ($hadLanguage)
    {
        New-ItemProperty -Path $keyPath -Name 'localization.language' -Value $originalLanguage `
            -PropertyType $originalKind -Force | Out-Null
    }
    elseif ($keyExisted)
    {
        Remove-ItemProperty -Path $keyPath -Name 'localization.language' -ErrorAction SilentlyContinue
    }
    else
    {
        Remove-Item -LiteralPath $keyPath -Force -ErrorAction SilentlyContinue
    }

    if ($failed.Count -ne 0)
    {
        throw ("Failed languages: {0}" -f ($failed -join ', '))
    }
}