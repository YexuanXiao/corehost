#! /usr/bin/env pwsh

[CmdletBinding()]
param(
    [Parameter(Mandatory, Position = 0)]
    [string] $Arm64,

    [Parameter(Mandatory, Position = 1)]
    [string] $X64,

    [Parameter(Mandatory)]
    [string] $Version,

    [string] $OutputPath = "CoreHost.msixbundle"
)

$ErrorActionPreference = "Stop"
$mappingPath = (New-TemporaryFile).FullName
$exitCode = 1

try {
    @(
        "[Files]",
        ('"{0}" "CoreHost_arm64.msix"' -f $Arm64),
        ('"{0}" "CoreHost_x64.msix"' -f $X64)
    ) | Set-Content -LiteralPath $mappingPath -Encoding ASCII

    & makeappx bundle /f $mappingPath /p $OutputPath /bv $Version /o
    $exitCode = $LASTEXITCODE
}
finally {
    Remove-Item -LiteralPath $mappingPath -Force -ErrorAction SilentlyContinue
}

exit $exitCode
