param(
    [string]$Dotnet = "dotnet",
    [string]$Jdk = $env:JAVA_HOME
)

$ErrorActionPreference = 'Stop'
if (-not $Jdk) { throw 'Set JAVA_HOME to JDK 17 or pass -Jdk.' }
$android = Join-Path $PSScriptRoot '../trace_connect_android'
$tests = Join-Path $android 'build/tests'
$java = Join-Path $Jdk 'bin/java.exe'
$javac = Join-Path $Jdk 'bin/javac.exe'
$src = Join-Path $android 'app/src/main/java/org/mt07/telmod'
$files = 'Telemetry','RideMetrics','TelemetrySession','ReplayLog','CaptureFile' | ForEach-Object {
    Join-Path $src "$_.java"
}
& $javac -encoding UTF-8 -d $tests (Join-Path $android 'ConnectTest.java') @files
if ($LASTEXITCODE) { throw 'Android host test compilation failed.' }
& $java -cp $tests org.mt07.telmod.ConnectTest $tests
if ($LASTEXITCODE) { throw 'Android host tests failed.' }

& $Dotnet build (Join-Path $PSScriptRoot 'TRACEConnect.csproj') --no-restore -c Release -r win-x64 --self-contained true
if ($LASTEXITCODE) { throw 'Windows build failed. Restore dependencies for win-x64 first.' }
$previous = $env:TRACE_CONNECT_TEST_DIR
try {
    $env:TRACE_CONNECT_TEST_DIR = (Resolve-Path -LiteralPath $tests).Path
    $exe = Join-Path $PSScriptRoot 'bin/Release/net10.0-windows10.0.19041.0/win-x64/TRACEConnect.exe'
    $process = Start-Process -FilePath $exe -ArgumentList '--self-test' -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode) { throw "Windows self-test failed. See $env:TEMP/mt07-self-test-error.txt" }
} finally {
    $env:TRACE_CONNECT_TEST_DIR = $previous
}
& $java -cp $tests org.mt07.telmod.ConnectTest $tests windows
if ($LASTEXITCODE) { throw 'Windows to Android replay failed.' }
Write-Output "Connect tests passed. Synthetic logs and Windows previews in $tests."
