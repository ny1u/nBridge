# nBridge 1.0.0 release gates

Results for the earlier 1.1.0 candidate do not establish validation of the renumbered binaries.

Local candidates only. Do not tag, publish, or grant redistribution rights before owner approval.

## Windows x64

Use BUILD.md and scripts/Package-Windows.ps1. Keep the existing AppId and class IDs. Deliver nBridge-Windows-x64-Setup.exe, nBridge-Windows-x64-VST3.zip and SHA256SUMS.txt. The manual archive contains the full bundle, including notices, and Manual-Install.txt. Test both languages, custom paths, same-version upgrade and removal in a disposable Windows VM with a saved preference fixture. Validate existing FL Studio projects, routing, window restoration, cross-process drag and long sessions on Windows 10 and 11. Never package user media, cache or logs.

## macOS arm64

The 1.1.0 ARM64 VST3 and AU archives and PKG passed native checks on macOS 26.7.3 with Xcode 26.6. Both formats passed pluginval level 10. The Steinberg validator passed 47/47 and auval passed. Default and custom installation paths and the VST3-only choice were verified. A separate Apple Silicon test of the production ScreenCaptureKit backend verified the system mix and per-application isolation using two independent test applications at 440 Hz and 1000 Hz. Both channels passed at 48 kHz with no dropped frames. The bundles use ad hoc signatures. The installer is unsigned and the packages are not notarized. See BUILD.md for the private verification workflow.

Test at least one real Apple Silicon Mac with both formats before distribution. Test denial and regrant, device changes, app restart, recording while the editor is closed, multiple instances and DAW shutdown. Inspect audio routing separately for out-of-process AU hosting. ScreenCaptureKit excludes the current process only. The controlled signal test does not cover DAW routing or helper processes in third-party applications. Verify signatures and notarization separately.

## Publication

Review THIRD_PARTY_NOTICES.md. Apply AGPL-3.0-only to the original code, confirm artwork rights, inventory all helper and codec dependencies and prepare matching source and notices for redistributable binaries. Keep the source archive separate from release binaries. Review the allowlist and hashes before publication. No credentials, signing keys, account cookies, test logs, build directories or local absolute developer paths belong in the repository.

The bundle component manifest describes installation destinations and product identity. Install each complete bundle without renaming it. Share no helper files or user settings across products. Keep macOS targets disabled in the shared installer until verified.
