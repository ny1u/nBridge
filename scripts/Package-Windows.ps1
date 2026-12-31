param([string]$Compiler = 'ISCC.exe', [switch]$ArchiveOnly)
$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..')
$dir = 'Release\Windows-x64'
New-Item -ItemType Directory -Force $dir | Out-Null
if (!$ArchiveOnly) {
    cmake --install build --config Release --prefix dist --component nBridge
    if ($LASTEXITCODE) {throw 'Install failed'}
}
$bundle = (Resolve-Path 'dist\nBridge.vst3').Path
$files = @(Get-ChildItem -LiteralPath $bundle -Recurse -File)
$expected = @('x86_64-win/nBridge.vst3')
$expected += 'LICENSE','COPYING.txt','DEPENDENCY_NOTICES.txt','JUCE-LICENSE.txt','VST3-SDK-LICENSE.txt','FFmpeg-LICENSE.txt','ffmpeg.exe','GPLv3.txt','moduleinfo.json','OFL-GoogleSansFlex.txt','spotdl-LICENSE.txt','spotdl.exe','THIRD_PARTY_NOTICES.md','yt-dlp-LICENSE.txt','yt-dlp.exe' | ForEach-Object {"Resources/$_"}
$contents = Join-Path $bundle 'Contents'
$actual = $files | ForEach-Object {[IO.Path]::GetRelativePath($contents, $_.FullName).Replace('\','/')}
if (Compare-Object $actual $expected) {throw 'Unexpected or missing bundle files'}
if (!$ArchiveOnly) {
    # Keep notices accurate when a fresh checkout uses the retained monthly build.
    $ffmpeg = Get-FileHash "$contents\Resources\ffmpeg.exe"
    if ($ffmpeg.Hash -eq 'B129FD21A9A826C4DFC1C01327CF36B50CB4B7ACA026F15A1CFB32573C2FA8F5') {
        $notice = (Get-Content THIRD_PARTY_NOTICES.md -Raw -Encoding utf8).
            Replace('N-129650-g2b5f17425f-20261208','N-129410-g7deb6639f9-20261130').
            Replace('autobuild-2026-12-08-12-40','autobuild-2026-11-30-12-45').
            Replace('2b5f17425f','7deb6639f9')
        Set-Content "$contents\Resources\THIRD_PARTY_NOTICES.md" -Value $notice -Encoding utf8
    }
    & $Compiler /Q installer\nBridge.iss
    if ($LASTEXITCODE) {throw 'Inno Setup failed'}
}
$zip = "$dir\nBridge-Windows-x64-VST3.zip"
Compress-Archive -Path $bundle,installer\Manual-Install.txt -DestinationPath $zip -Force
$test = Join-Path 'build' ('verify-' + [guid]::NewGuid())
Expand-Archive -LiteralPath $zip -DestinationPath $test
foreach ($f in $files) {
    $copy = Join-Path "$test\nBridge.vst3" $f.FullName.Substring($bundle.Length + 1)
    if ((Get-FileHash $f.FullName).Hash -ne (Get-FileHash $copy).Hash) {throw "Mismatch $copy"}
}
$zip,"$dir\nBridge-Windows-x64-Setup.exe" | ForEach-Object {
    (Get-FileHash $_).Hash.ToLowerInvariant() + '  ' + (Split-Path $_ -Leaf)
} | Set-Content "$dir\SHA256SUMS.txt" -Encoding ascii
