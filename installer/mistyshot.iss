; MistyShot: per-user Inno Setup installer.
;
; Build (Windows, Inno Setup 6), after a Release build of the app:
;   iscc installer\mistyshot.iss /DMyAppVersion=1.0.0
; To update, just run a newer installer over the old one: it closes the
; running app, replaces it and starts it again.

#define MyAppName "MistyShot"
#define MyAppPublisher "David Ambrozio"
#define MyAppExeName "mistyshot.exe"

#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif
#ifndef MyAppExeDir
  #define MyAppExeDir "..\build\Release"
#endif

[Setup]
; Fixed for this app: it is what lets a new version install over the old one.
AppId={{5D86280A-199B-41A0-858F-D090DDF642F1}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
DisableDirPage=yes
; Per-user install, no admin prompt.
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Closes the running tray app before replacing it; [Run] starts it again.
CloseApplications=force
RestartApplications=no
OutputDir=output
OutputBaseFilename=MistyShotSetup-{#MyAppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\res\mistyshot.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName}

[Languages]
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[Tasks]
Name: "autostart"; Description: "Iniciar o MistyShot junto com o Windows"

[Files]
Source: "{#MyAppExeDir}\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"

[Registry]
; Same value the app's own "Iniciar com o Windows" menu item toggles.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; \
  ValueName: "{#MyAppName}"; ValueData: """{app}\{#MyAppExeName}"""; Tasks: autostart; \
  Flags: uninsdeletevalue
; Unticked on reinstall/update: drop a stale entry.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; \
  ValueName: "{#MyAppName}"; Tasks: not autostart; Flags: deletevalue uninsdeletevalue

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Abrir o MistyShot agora"; \
  Flags: nowait postinstall skipifsilent
; Silent installs (updates) bring the app back without asking.
Filename: "{app}\{#MyAppExeName}"; Flags: nowait; Check: WizardSilent

[UninstallRun]
Filename: "{cmd}"; Parameters: "/C taskkill /IM {#MyAppExeName} /F"; Flags: runhidden; \
  RunOnceId: "StopMistyShot"
