param(
    [Parameter(Mandatory)][ValidateSet('directions','defense')][string]$Variant,
    [string]$CfsRoot = $(if ($env:VOICEHID_CFS_ROOT) { $env:VOICEHID_CFS_ROOT } else { 'C:/analog/cfs/2.3.0' }),
    [switch]$BenchCapture
)
$ErrorActionPreference = 'Stop'
$CfsRoot = (Resolve-Path -LiteralPath $CfsRoot).Path.Replace('\','/')
$project = Join-Path $PSScriptRoot $Variant
$destination = Join-Path $project $(if ($BenchCapture) { 'build-bench' } else { 'build' })
foreach ($file in @('cnn.c','cnn.h','weights.h','sampledata.h','sampleoutput.h')) {
    if (!(Test-Path -LiteralPath (Join-Path $project $file))) {
        throw "Run generate_model.py for $Variant in the ai8x-synthesis environment before building."
    }
}
if (!(Test-Path -LiteralPath "$CfsRoot/make.exe") -or !(Test-Path -LiteralPath "$CfsRoot/SDK/MAX/Tools/SBT")) {
    throw 'Set VOICEHID_CFS_ROOT to the CodeFusion Studio installation containing SDK/MAX.'
}

$previousPath = $env:PATH
try {
    $env:PATH = "$CfsRoot/Tools/gcc/arm-none-eabi/bin;$CfsRoot/Tools/git/usr/bin;$CfsRoot;$previousPath"
    & "$CfsRoot/make.exe" -C $project -j4 "MAXIM_PATH=$CfsRoot/SDK/MAX" TARGET=MAX78000 TARGET_UC=MAX78000 TARGET_LC=max78000 COMPILER=GCC BOARD=FTHR_RevA PROJECT=max78000_voicehid "BUILD_DIR=$($destination.Replace('\','/'))" VOICE_LINK_BAUD=2500000 VOICE_HOP_SAMPLES=80 VOICE_ADAPTIVE_GATE=0 VOICE_FAST_CONFIRM=0 "VOICE_BENCH_CAPTURE=$([int]$BenchCapture.IsPresent)" _OS=windows SHELL=cmd.exe release
    if ($LASTEXITCODE) { throw "MAX78000 $Variant build failed." }
} finally {
    $env:PATH = $previousPath
}
