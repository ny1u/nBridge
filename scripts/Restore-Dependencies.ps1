# Restores the exact large dependencies used by nBridge.
# Run from any directory: powershell -File scripts\Restore-Dependencies.ps1
# Existing matching files are kept; no Visual Studio or Python is required.
[CmdletBinding()]
param(
    [switch]$JuceOnly,
    [switch]$MediaToolsOnly
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$root = Split-Path -Parent $PSScriptRoot
$juceDir = Join-Path $root 'third_party\JUCE'
$binDir = Join-Path $root 'Resources\bin'
$work = Join-Path $env:TEMP 'nBridge-dependency-restore'
New-Item -ItemType Directory -Path $work -Force | Out-Null
New-Item -ItemType Directory -Path $binDir -Force | Out-Null

$juceCommit = '51d11a2be6d5c97ccf12b4e5e827006e19f0555a'
$ffmpegUrl = 'https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/ffmpeg-N-129410-g7deb6639f9-win64-lgpl.zip'
# The original daily archive expired. Preserve verified existing installations.
$ffmpegArchiveHash = 'b63089a6e0f4f5d15f5e7f84b230277dedbe1d5db23f0ab0b21200589ce58237'
$originalFfmpegHash = '6E1E81C2A3968D6BC365A6EE2ACD00578E8882751BD25B68DDBF13062B15D15D'
$ffmpegHash = 'B129FD21A9A826C4DFC1C01327CF36B50CB4B7ACA026F15A1CFB32573C2FA8F5'
$ytdlpUrl = 'https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.06/yt-dlp.exe'
$ytdlpHash = 'AC8ABEF21E2C2A6A341CFF7969B05497AAD40390B22BEB5AB1BD1CDCF8792DF5'
$spotdlUrl = 'https://github.com/spotDL/spotify-downloader/releases/download/v4.6.0/spotdl-4.6.0-win32.exe'
$spotdlHash = 'E674030C3337CD74120A3A086887CE1A5195765CFC17E1971A2807E0A398B505'

function Get-Download([string]$Url, [string]$Destination) {
    Write-Host "Downloading $Url"
    Invoke-WebRequest -Uri $Url -OutFile $Destination -UseBasicParsing
}

function Test-Hash([string]$Path, [string]$Expected) {
    return (Test-Path $Path) -and ((Get-FileHash $Path -Algorithm SHA256).Hash -eq $Expected)
}

function Install-Binary([string]$Name, [string]$Url, [string]$ExpectedHash) {
    $destination = Join-Path $binDir $Name
    if (Test-Hash $destination $ExpectedHash) {
        Write-Host "$Name is already present and matches the pinned SHA-256."
        return
    }

    $download = Join-Path $work $Name
    Get-Download $Url $download
    if (-not (Test-Hash $download $ExpectedHash)) {
        Remove-Item $download -Force -ErrorAction SilentlyContinue
        throw "$Name does not match the pinned SHA-256. The upstream asset may have changed; do not use it."
    }
    Copy-Item $download $destination -Force
    Remove-Item $download -Force
    Write-Host "Installed $Name"
}

if (-not $MediaToolsOnly) {
    if (Test-Path (Join-Path $juceDir 'CMakeLists.txt')) {
        Write-Host 'JUCE is already present. Its pinned commit is not modified.'
    } else {
        if (Test-Path $juceDir) {
            throw "$juceDir exists but is incomplete. Move it aside and run this script again."
        }

        $zip = Join-Path $work 'JUCE.zip'
        $extract = Join-Path $work 'JUCE-extract'
        if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
        Get-Download "https://github.com/juce-framework/JUCE/archive/$juceCommit.zip" $zip
        Expand-Archive -Path $zip -DestinationPath $extract -Force
        $expanded = Join-Path $extract "JUCE-$juceCommit"
        New-Item -ItemType Directory -Path (Split-Path -Parent $juceDir) -Force | Out-Null
        Move-Item $expanded $juceDir
        Remove-Item $zip -Force
        Remove-Item $extract -Recurse -Force

        if (-not (Test-Path (Join-Path $juceDir 'modules\juce_audio_processors\format_types\VST3_SDK\LICENSE.txt'))) {
            throw 'JUCE was restored, but the bundled Steinberg VST3 SDK was not found.'
        }
        Write-Host "Restored JUCE 8.0.4 at commit $juceCommit, including the VST3 SDK."
    }
}

if (-not $JuceOnly) {
    $ffmpeg = Join-Path $binDir 'ffmpeg.exe'
    if ((Test-Hash $ffmpeg $ffmpegHash) -or (Test-Hash $ffmpeg $originalFfmpegHash)) {
        Write-Host 'ffmpeg.exe is already present and matches the pinned SHA-256.'
    } else {
        $zip = Join-Path $work 'ffmpeg.zip'
        $extract = Join-Path $work 'ffmpeg-extract'
        if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
        Get-Download $ffmpegUrl $zip
        if (-not (Test-Hash $zip $ffmpegArchiveHash)) { throw 'Unexpected FFmpeg archive hash.' }
        Expand-Archive -Path $zip -DestinationPath $extract -Force
        $found = Get-ChildItem $extract -Recurse -Filter ffmpeg.exe | Select-Object -First 1
        if ($null -eq $found) { throw 'ffmpeg.exe was not found in the downloaded LGPL package.' }
        if (-not (Test-Hash $found.FullName $ffmpegHash)) {
            throw 'The extracted ffmpeg.exe does not match the pinned SHA-256.'
        }
        Copy-Item $found.FullName $ffmpeg -Force
        Remove-Item $zip -Force
        Remove-Item $extract -Recurse -Force
        Write-Host 'Installed ffmpeg.exe from the pinned LGPL static package.'
    }

    Install-Binary 'yt-dlp.exe' $ytdlpUrl $ytdlpHash
    Install-Binary 'spotdl.exe' $spotdlUrl $spotdlHash
}

Write-Host 'Dependency restoration complete. License texts remain in Resources/bin and third_party/JUCE.'
