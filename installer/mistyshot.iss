; MistyShot: Inno Setup installer.
;
; Installs to Program Files (admin, once) because the app runs elevated:
; that lets its PrintScreen hook work in games that run as administrator.
; It is started by a scheduled task with the highest run level, so neither
; logon nor the Start menu shortcut show a UAC prompt.
;
; Build (Windows, Inno Setup 6), after a Release build of the app:
;   iscc installer\mistyshot.iss /DMyAppVersion=1.1.0
; To update, run a newer installer over the old one: it closes the running
; app, replaces it and starts it again.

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
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Closes the running app before replacing it; the Run section starts it again.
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
; Started unelevated, the app hands over to the elevated scheduled task.
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"

[Run]
; Creates the scheduled task (with or without the logon trigger).
Filename: "{app}\{#MyAppExeName}"; Parameters: "--install-task 1"; Tasks: autostart; \
  Flags: runhidden waituntilterminated
Filename: "{app}\{#MyAppExeName}"; Parameters: "--install-task 0"; Tasks: not autostart; \
  Flags: runhidden waituntilterminated
; Starts the app through the task, so it isn't a child of the installer.
Filename: "{sys}\schtasks.exe"; Parameters: "/Run /TN MistyShot"; \
  Description: "Abrir o MistyShot agora"; Flags: runhidden nowait postinstall skipifsilent
Filename: "{sys}\schtasks.exe"; Parameters: "/Run /TN MistyShot"; Flags: runhidden nowait; \
  Check: WizardSilent

[UninstallRun]
Filename: "{cmd}"; Parameters: "/C taskkill /IM {#MyAppExeName} /F"; Flags: runhidden; \
  RunOnceId: "StopMistyShot"
Filename: "{app}\{#MyAppExeName}"; Parameters: "--remove-task"; Flags: runhidden; \
  RunOnceId: "RemoveTask"

[Code]
// 1.0.0 installed per user (in %LOCALAPPDATA%). Remove that copy first so
// there is a single MistyShot.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Uninstaller: String;
  Code: Integer;
begin
  Result := '';
  if RegQueryStringValue(HKCU,
      'Software\Microsoft\Windows\CurrentVersion\Uninstall\{5D86280A-199B-41A0-858F-D090DDF642F1}_is1',
      'UninstallString', Uninstaller) then
    Exec(RemoveQuotes(Uninstaller), '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE,
      ewWaitUntilTerminated, Code);
end;
