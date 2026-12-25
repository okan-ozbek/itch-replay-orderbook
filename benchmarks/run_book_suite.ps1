[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [Parameter(Mandatory)][string]$Capture,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateRange(1, 100)][int]$Repetitions = 5,
    [ValidateRange(-1, 62)][int]$Cpu = -1,
    [switch]$Trace
)

$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$captureFile = (Resolve-Path -LiteralPath $Capture).Path
$destination = (New-Item -ItemType Directory -Force -Path $OutputDirectory).FullName
$book = Join-Path $build 'itch_replay_bench.exe'
$latency = Join-Path $build 'itch_replay_latency.exe'
$process = Get-Process -Id $PID
$previousAffinity = $process.ProcessorAffinity
$revision = git rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'Could not identify the Git revision' }
$modified = @(git status --porcelain --untracked-files=no)
[ordered]@{
    revision = $revision
    modified = $modified
    capture = [IO.Path]::GetFileName($captureFile)
    repetitions = $Repetitions
    logical_cpu = $Cpu
    processor = $env:PROCESSOR_IDENTIFIER
    build = $build
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $destination 'run.json') -Encoding utf8

function Invoke-UpdateBenchmark([string]$Symbol, [string]$Name, [string[]]$Extra) {
    $options = @(
        '--benchmark_min_time=0.15s', "--benchmark_repetitions=$Repetitions",
        '--benchmark_enable_random_interleaving=true', '--benchmark_out_format=json',
        "--benchmark_out=$(Join-Path $destination "$Name.json")"
    )
    & $book $captureFile $Symbol @Extra @options
    if ($LASTEXITCODE -ne 0) { throw "$Name failed with exit $LASTEXITCODE" }
}

try {
    if ($Cpu -ge 0) {
        $process.ProcessorAffinity = [IntPtr]([long]1 -shl $Cpu)
    }

    Invoke-UpdateBenchmark 'AAPL' 'aapl-book-updates' @()
    $amznFilter = '--benchmark_filter=^book_(updates|updates_and_quotes)/(map|indexed-ladder)/real_time$'
    Invoke-UpdateBenchmark 'AMZN' 'amzn-default' @($amznFilter)
    Invoke-UpdateBenchmark 'AMZN' 'amzn-shifted' @($amznFilter, '--ladder-base-cents', '160000')

    & $latency $captureFile AAPL --counts (Join-Path $destination 'aapl-latency-counts.csv') |
        Set-Content -LiteralPath (Join-Path $destination 'aapl-latency.csv') -Encoding utf8
    if ($LASTEXITCODE -ne 0) { throw "Latency benchmark failed with exit $LASTEXITCODE" }

    if ($Trace) {
        $instance = "itch-replay-$PID"
        & wpr -start CPU -filemode -instancename $instance
        if ($LASTEXITCODE -ne 0) { throw "WPR start failed with exit $LASTEXITCODE" }
        try {
            # Keep traced measurements separate from the benchmark results.
            & $latency $captureFile AAPL |
                Set-Content -LiteralPath (Join-Path $destination 'aapl-traced-latency.csv') -Encoding utf8
            if ($LASTEXITCODE -ne 0) { throw "Traced benchmark failed with exit $LASTEXITCODE" }
        } finally {
            & wpr -stop (Join-Path $destination 'aapl-cpu.etl') -instancename $instance
            if ($LASTEXITCODE -ne 0) { throw "WPR stop failed with exit $LASTEXITCODE" }
        }
    }
} finally {
    $process.ProcessorAffinity = $previousAffinity
}
