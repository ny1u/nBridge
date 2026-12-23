# nBridge 1.1.0 release gates

Local candidates only. Do not tag, publish, or grant redistribution rights before owner approval.

## Windows x64

Use BUILD.md and scripts/Package-Windows.ps1. Keep the existing AppId and class IDs. Deliver nBridge-Windows-x64-Setup.exe, nBridge-Windows-x64-VST3.zip and SHA256SUMS.txt. The manual archive contains the full bundle, including notices, and Manual-Install.txt. Test both languages, custom paths, same-version upgrade and removal in a disposable Windows VM with a saved preference fixture. Validate existing FL Studio projects, routing, window restoration, cross-process drag and long sessions on Windows 10 and 11. Never package user media, cache or logs.

## macOS arm64

Experimental. Run the manually dispatched workflow on a private macOS ARM64 runner with an approved minutes budget. Check nBridge-macOS-arm64.pkg and the separate -VST3.zip and -AU.zip files. Test at least one real Apple Silicon Mac with both formats before distribution. Test denial and regrant, device changes, app restart, recording while the editor is closed, multiple instances and DAW shutdown. Inspect audio routing separately for out-of-process AU hosting. ScreenCaptureKit excludes the current process only. The runner preflight cannot establish real audio capture. Verify signatures and notarization separately.

## Publication

Review THIRD_PARTY_NOTICES.md. Obtain owner approval for the project license and artwork, confirm JUCE and the bundled VST3 SDK license route, inventory all helper and codec dependencies and prepare matching source and notices for redistributable binaries. Keep the source archive separate from release binaries. Review the allowlist and hashes before publication. No credentials, signing keys, account cookies, test logs, build directories or local absolute developer paths belong in the repository.

The bundle component manifest describes installation destinations and product identity. Install each complete bundle without renaming it. Share no helper files or user settings across products. Keep macOS targets disabled in the shared installer until verified.
