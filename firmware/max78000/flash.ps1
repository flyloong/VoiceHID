param(
    [Parameter(Mandatory)][ValidateSet('directions','defense')][string]$Variant,
    [string]$CfsRoot = $(if ($env:VOICEHID_CFS_ROOT) { $env:VOICEHID_CFS_ROOT } else { 'C:/analog/cfs/2.3.0' }),
    [switch]$BenchCapture
)
$ErrorActionPreference = 'Stop'
$folder = if ($BenchCapture) { 'build-bench' } else { 'build' }
$elf = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "$Variant/$folder/max78000_voicehid.elf")).Path.Replace('\','/')
$openocd = Join-Path $CfsRoot 'Tools/openocd'
& "$openocd/bin/openocd.exe" -s "$openocd/share/openocd/scripts" -f interface/cmsis-dap.cfg -f target/max78000.cfg -c "program {$elf} verify reset exit"
if ($LASTEXITCODE) { throw "MAX78000 $Variant flash or verify failed." }
