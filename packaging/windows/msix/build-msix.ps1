<#
.SYNOPSIS
  Wrap the portable Windows folder in an MSIX for the Microsoft Store.

.DESCRIPTION
  Takes the folder packaging/windows/deploy.sh produces
  (build-windows/LangPlayer, containing langplayer.exe, qt.conf and the Qt /
  libmpv DLLs), copies it into an MSIX layout, fills the Partner Center
  identity placeholders in AppxManifest.xml, adds the tile assets, and packs
  it with makeappx from the Windows SDK.

  The result is UNSIGNED on purpose: upload it to Partner Center as-is and
  Microsoft re-signs it for the Store. Do not sign it with your own
  certificate for a Store submission. Signing (-SignCert) is only for
  sideloading a test package on your own machine, and then the certificate
  subject must exactly match -Publisher.

.EXAMPLE
  .\packaging\windows\msix\build-msix.ps1 `
    -DistDir build-windows\LangPlayer `
    -IdentityName "12345Palash.LangPlayer" `
    -Publisher "CN=00000000-0000-0000-0000-000000000000" `
    -PublisherDisplayName "Palash"

  Identity values come from Partner Center: your app > Product management >
  Product identity. They must match exactly or the upload is rejected.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$DistDir,
    [Parameter(Mandatory = $true)][string]$IdentityName,
    [Parameter(Mandatory = $true)][string]$Publisher,
    [Parameter(Mandatory = $true)][string]$PublisherDisplayName,
    [string]$Version = "0.1.15.0",
    [string]$OutputDir = "build-windows",
    [string]$SignCert,
    [string]$SignCertPassword
)
$ErrorActionPreference = "Stop"

if ($Version -notmatch '^\d+\.\d+\.\d+\.0$') {
    throw "Version must be four-part with a trailing 0 for the Store (got $Version)"
}
$exe = Join-Path $DistDir "langplayer.exe"
if (-not (Test-Path $exe)) { throw "langplayer.exe not found in $DistDir - run packaging/windows/deploy.sh first" }
if (-not (Test-Path (Join-Path $DistDir "qt.conf"))) {
    throw "qt.conf missing in $DistDir - the packaged app would exit silently; rebuild with deploy.sh"
}

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$layout = Join-Path $OutputDir "msix-layout"
if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
New-Item -ItemType Directory -Path $layout | Out-Null
Copy-Item (Join-Path $DistDir "*") $layout -Recurse -Force

# Tile assets: generate from the repo icon if they are not already there.
$assetsSrc = Join-Path $here "assets"
if (-not (Test-Path (Join-Path $assetsSrc "Square150x150Logo.png"))) {
    $python = Get-Command python -ErrorAction SilentlyContinue
    if (-not $python) { $python = Get-Command python3 -ErrorAction SilentlyContinue }
    if (-not $python) { throw "Assets missing and Python not found. Run generate-assets.py (needs Pillow) first." }
    & $python.Source (Join-Path $here "generate-assets.py")
    if ($LASTEXITCODE -ne 0) { throw "generate-assets.py failed" }
}
$assetsDst = Join-Path $layout "Assets"
New-Item -ItemType Directory -Path $assetsDst | Out-Null
Copy-Item (Join-Path $assetsSrc "*.png") $assetsDst -Force

# Fill the manifest placeholders.
$manifest = Get-Content (Join-Path $here "AppxManifest.xml") -Raw
$manifest = $manifest.Replace("__PARTNER_CENTER_IDENTITY_NAME__", $IdentityName)
$manifest = $manifest.Replace("__PARTNER_CENTER_PUBLISHER__", $Publisher)
$manifest = $manifest.Replace("__PARTNER_CENTER_PUBLISHER_DISPLAY_NAME__", $PublisherDisplayName)
$manifest = $manifest -replace '(?<=\s)Version="[0-9]+\.[0-9]+\.[0-9]+\.0"', ('Version="{0}"' -f $Version)
if ($manifest -match "__PARTNER_CENTER_") { throw "Unreplaced placeholder left in manifest" }
Set-Content (Join-Path $layout "AppxManifest.xml") $manifest -Encoding UTF8

function Find-SdkTool([string]$Name) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $kits = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    if (Test-Path $kits) {
        $found = Get-ChildItem $kits -Directory |
            Sort-Object Name -Descending |
            ForEach-Object { Join-Path $_.FullName "x64\$Name" } |
            Where-Object { Test-Path $_ } |
            Select-Object -First 1
        if ($found) { return $found }
    }
    return $null
}

$makeappx = Find-SdkTool "makeappx.exe"
if (-not $makeappx) {
    Write-Warning "makeappx.exe not found (install the Windows SDK). Layout is ready in $layout"
    Write-Warning "Pack it later with: makeappx pack /d `"$layout`" /p LangPlayer_$Version`_x64.msix /o"
    return
}
$msix = Join-Path $OutputDir "LangPlayer_$Version`_x64.msix"
& $makeappx pack /d $layout /p $msix /o
if ($LASTEXITCODE -ne 0) { throw "makeappx failed with exit code $LASTEXITCODE" }
Write-Host "Built unsigned MSIX: $msix"
Write-Host "Upload this file to Partner Center as-is; Microsoft signs it. Do not sign it yourself."

if ($SignCert) {
    $signtool = Find-SdkTool "signtool.exe"
    if (-not $signtool) { throw "signtool.exe not found (install the Windows SDK)" }
    Write-Warning "Signing for sideload testing only - a Store upload must stay unsigned."
    $signArgs = @("sign", "/fd", "SHA256", "/f", $SignCert)
    if ($SignCertPassword) { $signArgs += @("/p", $SignCertPassword) }
    $signArgs += $msix
    & $signtool @signArgs
    if ($LASTEXITCODE -ne 0) { throw "signtool failed with exit code $LASTEXITCODE" }
    Write-Host "Signed (sideload only): $msix"
}
