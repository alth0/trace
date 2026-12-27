param(
    [string]$Dotnet = "dotnet",
    [switch]$SelfTest
)

$ErrorActionPreference = "Stop"
$project = Join-Path $PSScriptRoot "TurnScopeConnect.csproj"
$dist = Join-Path $PSScriptRoot "dist"
& $Dotnet publish $project -c Release -r win-x64 --self-contained true -o $dist
if ($LASTEXITCODE -ne 0) { throw "Windows companion build failed." }

if ($SelfTest) {
    $previousPath = $env:PATH
    try {
        $env:PATH = "$env:SystemRoot\System32"
        $process = Start-Process -FilePath (Join-Path $dist "TurnScopeConnect.exe") -ArgumentList "--self-test" -WindowStyle Hidden -Wait -PassThru
        if ($process.ExitCode -ne 0) { throw "Windows companion self-test failed." }
    } finally {
        $env:PATH = $previousPath
    }
}
Write-Host "Application: $(Join-Path $dist 'TurnScopeConnect.exe')"
