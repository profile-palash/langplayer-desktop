param(
    [Parameter(Mandatory = $true)][string]$Version
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$tempRoot = Join-Path ([IO.Path]::GetTempPath()) ("langplayer-msix-test-" + [guid]::NewGuid().ToString("N"))
$msixDir = Join-Path $tempRoot "msix"
$assetsDir = Join-Path $msixDir "assets"
$distDir = Join-Path $tempRoot "dist"
$outputDir = Join-Path $tempRoot "output"
$oldPath = $env:PATH
$oldSdkRoot = ${env:ProgramFiles(x86)}

try {
    New-Item -ItemType Directory -Path $assetsDir, $distDir, $outputDir | Out-Null
    Copy-Item (Join-Path $repoRoot "packaging/windows/msix/build-msix.ps1") $msixDir
    Copy-Item (Join-Path $repoRoot "packaging/windows/msix/AppxManifest.xml") $msixDir
    New-Item -ItemType File -Path (Join-Path $assetsDir "Square150x150Logo.png") | Out-Null
    New-Item -ItemType File -Path (Join-Path $distDir "langplayer.exe") | Out-Null
    New-Item -ItemType File -Path (Join-Path $distDir "qt.conf") | Out-Null

    $env:PATH = ""
    ${env:ProgramFiles(x86)} = Join-Path $tempRoot "empty-sdk"
    $result = & (Join-Path $msixDir "build-msix.ps1") `
        -DistDir $distDir `
        -IdentityName "12345Palash.LangPlayer" `
        -Publisher "CN=00000000-0000-0000-0000-000000000000" `
        -PublisherDisplayName "Palash" `
        -Version $Version `
        -OutputDir $outputDir 3>&1 2>&1 | Out-String

    $manifestPath = Join-Path $outputDir "msix-layout/AppxManifest.xml"
    $manifest = Get-Content $manifestPath -Raw
    foreach ($expected in @(
        'Name="12345Palash.LangPlayer"',
        'Publisher="CN=00000000-0000-0000-0000-000000000000"',
        "<PublisherDisplayName>Palash</PublisherDisplayName>",
        ('Version="{0}"' -f $Version),
        'MinVersion="10.0.17763.0"',
        'MaxVersionTested="10.0.26100.0"'
    )) {
        if (-not $manifest.Contains($expected)) {
            throw "Generated manifest is missing expected value: $expected"
        }
    }
    if ($manifest -match "__PARTNER_CENTER_") {
        throw "Generated manifest contains an unreplaced Partner Center placeholder"
    }
    if (-not $result.Contains("LangPlayer_${Version}_x64.msix")) {
        throw "Packager did not report the expected unsigned MSIX filename"
    }

    Write-Output "MSIX manifest substitution regression test passed"
}
finally {
    $env:PATH = $oldPath
    ${env:ProgramFiles(x86)} = $oldSdkRoot
    Remove-Item $tempRoot -Recurse -Force -ErrorAction SilentlyContinue
}
