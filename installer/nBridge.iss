; nBridge Windows installer
; Build after packaging dist/nBridge.vst3 (see BUILD.md):
;   ISCC.exe installer\nBridge.iss

#define MyAppName "nBridge"
#define MyAppVersion "1.1.0"
#define MyAppPublisher "ny1u"

[Setup]
; Keep this AppId stable so future installers upgrade the same installation.
AppId={{7E4A3F6D-2C85-4E19-9C60-4C2F9D4C6A11}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
VersionInfoVersion={#MyAppVersion}.0
VersionInfoProductVersion={#MyAppVersion}.0
VersionInfoCompany={#MyAppPublisher}
VersionInfoDescription={#MyAppName} VST3 Installer
VersionInfoProductName={#MyAppName}

; Standard system-wide VST3 location. The directory page stays available:
; the user may select either a VST3 parent folder or an explicit nBridge.vst3
; bundle folder. NormalizeBundleDir() guarantees exactly one bundle directory.
DefaultDirName={commoncf}\VST3
UsePreviousAppDir=yes
DisableDirPage=no
DisableWelcomePage=no
AppendDefaultDirName=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041

; Do not close or restart a DAW that may have the plug-in loaded.
CloseApplications=no
RestartApplications=no

; Inno Setup's native dark wizard, with nBridge artwork and accent colour.
WizardStyle=modern dark includetitlebar
WizardImageFile=assets\WizardImage.bmp
WizardSmallImageFile=assets\WizardSmallImage.bmp
SetupIconFile=assets\nBridge.ico
DisableProgramGroupPage=yes


OutputDir=..\Release\Windows-x64
OutputBaseFilename={#MyAppName}-Windows-x64-Setup
Compression=lzma2/max
SolidCompression=yes
LZMAUseSeparateProcess=yes

; Registered in Windows Settings > Apps for clean per-product uninstall.
CreateUninstallRegKey=yes
UninstallDisplayName={#MyAppName}
UninstallDisplayIcon={uninstallexe}
; Keep uninstall bookkeeping out of the shared VST3 directory and out of the
; user's %APPDATA%\nBridge settings/cache.
UninstallFilesDir={commonappdata}\nBridge\Installer

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"; InfoAfterFile: "ReadMe.txt"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"; InfoAfterFile: "ReadMe.ru.txt"

[CustomMessages]
en.BadPath=Choose a valid absolute destination folder, for example
ru.BadPath=Укажите полный путь к папке установки, например
en.CreateError=The destination folder could not be created
ru.CreateError=Не удалось создать папку установки
en.WriteError=nBridge cannot write to this folder. Choose another folder or run Setup as administrator.
ru.WriteError=Не удалось записать файл. Выберите другую папку или запустите установщик от имени администратора.
en.CustomPath=This is a custom VST3 folder. Add its parent to the DAW scan paths and rescan plug-ins. Install here?
ru.CustomPath=Выбран нестандартный путь VST3. Добавьте родительскую папку в список сканирования DAW. Установить сюда?

[Files]
; Release bundle only: the VST3 DLL plus embedded fonts and the bundled
; FFmpeg/yt-dlp/spotDL executables and their license texts.
Source: "..\dist\nBridge.vst3\*"; DestDir: "{app}\nBridge.vst3"; \
  Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
; Installed files and uninstall records are removed by Inno automatically.
; Never remove user settings, downloads, converted files or other plug-ins.
Type: dirifempty; Name: "{app}\nBridge.vst3"
Type: dirifempty; Name: "{commonappdata}\nBridge\Installer"
Type: dirifempty; Name: "{commonappdata}\nBridge"

[Code]
function NormalizeInstallRoot(Dir: String): String;
begin
  Dir := RemoveBackslashUnlessRoot(Trim(Dir));
  // {app} is always the VST3 parent. Accept an explicit bundle path too,
  // but strip it so [Files] can append nBridge.vst3 exactly once.
  if CompareText(ExtractFileName(Dir), 'nBridge.vst3') = 0 then
    Result := ExtractFileDir(Dir)
  else
    Result := Dir;
end;

procedure NormalizeInstallRootOnInstall;
begin
  WizardForm.DirEdit.Text := NormalizeInstallRoot(WizardForm.DirEdit.Text);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  // Silent installations do not click Next, so normalize here as well.
  if CurStep = ssInstall then
    NormalizeInstallRootOnInstall;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  InstallRoot, BundleDir, TestFile, StandardDir: String;
begin
  Result := True;
  if CurPageID <> wpSelectDir then
    exit;

  InstallRoot := NormalizeInstallRoot(WizardForm.DirEdit.Text);
  BundleDir := AddBackslash(InstallRoot) + 'nBridge.vst3';
  if (Length(InstallRoot) < 2) or (ExtractFileDrive(InstallRoot) = '') or
     (Pos('*', InstallRoot) > 0) or (Pos('?', InstallRoot) > 0) then
  begin
    MsgBox(CustomMessage('BadPath') + #13#10 +
           'C:\Program Files\Common Files\VST3', mbError, MB_OK);
    Result := False;
    exit;
  end;

  // Create the requested structure before installation and prove that this
  // account can write there. The probe file is removed immediately.
  if not ForceDirectories(BundleDir) then
  begin
    MsgBox(CustomMessage('CreateError') + #13#10 + BundleDir,
           mbError, MB_OK);
    Result := False;
    exit;
  end;

  TestFile := AddBackslash(BundleDir) + 'nBridge-write-test-'
              + GetDateTimeString('yyyymmddhhnnsszzz', '-', '-') + '.tmp';
  if not SaveStringToFile(TestFile, 'nBridge write test', False) then
  begin
    MsgBox(CustomMessage('WriteError') + #13#10 + BundleDir, mbError, MB_OK);
    Result := False;
    exit;
  end;
  DeleteFile(TestFile);

  WizardForm.DirEdit.Text := InstallRoot;
  StandardDir := NormalizeInstallRoot(ExpandConstant('{commoncf}\VST3'));
  if (not WizardSilent) and (CompareText(InstallRoot, StandardDir) <> 0) then
  begin
    if MsgBox(CustomMessage('CustomPath') + #13#10 + BundleDir, mbConfirmation, MB_YESNO) <> IDYES then
    begin
      Result := False;
      exit;
    end;
  end;
end;


