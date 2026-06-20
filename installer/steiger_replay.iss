; ---------------------------------------------------------------------------
; STEiGER Replay — Inno Setup installer script.
;
; Build prerequisites:
;   * Inno Setup 6.x (https://jrsoftware.org/isinfo.php)
;   * The Release build of "STEiGER Replay.exe" produced by CMake at
;     ${BuildDir}\STEiGER Replay.exe
;   * FFmpeg shared DLLs (avformat-*.dll, avcodec-*.dll, avutil-*.dll) next
;     to the exe — copied into the build dir as a post-build step.
;
; Build command (PowerShell, from repo root):
;   ISCC /DBuildDir=".\build\Release" /DAppVersion="0.1.0" installer\steiger_replay.iss
;
; Run-on-startup is exposed as an optional task — Inno Setup writes the
; Registry Run entry only if the user ticks the box during install. The
; key is HKCU so no UAC prompt is needed at first launch.
;
; The installer does NOT bundle NVENC. NVENC ships in the user's NVIDIA
; driver (nvEncodeAPI64.dll); STEiGER Replay loads it dynamically at run
; time and fails with an explicit error message if it's missing.
; ---------------------------------------------------------------------------

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\build\Release"
#endif

[Setup]
AppId={{8C2C4A9D-3F4C-4F0B-9F90-3A3F2C7D7E10}
AppName=STEiGER Replay
AppVersion={#AppVersion}
AppPublisher=STEiGER
AppPublisherURL=https://example.invalid/steiger
AppSupportURL=https://example.invalid/steiger/support
AppUpdatesURL=https://example.invalid/steiger/updates
DefaultDirName={autopf}\STEiGER Replay
DefaultGroupName=STEiGER Replay
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\STEiGER Replay.exe
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
OutputDir=Output
OutputBaseFilename=steiger-replay-{#AppVersion}-setup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
MinVersion=10.0.19041
SetupIconFile=..\resources\steiger.ico
UninstallFilesDir={app}

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "startmenuicon";  Description: "Create a Start Menu shortcut"; GroupDescription: "Shortcuts:"; Flags: checkedonce
Name: "desktopicon";    Description: "Create a desktop shortcut";     GroupDescription: "Shortcuts:"; Flags: unchecked
Name: "launchatlogin";  Description: "Start STEiGER Replay automatically when I sign in"; GroupDescription: "Startup:"; Flags: unchecked

[Files]
Source: "{#BuildDir}\STEiGER Replay.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\*.dll";              DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\LICENSE";                     DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\README.md";                   DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist

[Icons]
Name: "{group}\STEiGER Replay";   Filename: "{app}\STEiGER Replay.exe"; Tasks: startmenuicon
Name: "{group}\Uninstall STEiGER Replay"; Filename: "{uninstallexe}";   Tasks: startmenuicon
Name: "{autodesktop}\STEiGER Replay"; Filename: "{app}\STEiGER Replay.exe"; Tasks: desktopicon

[Registry]
; HKCU Run entry — per-user, no elevation required at launch.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; \
    ValueType: string; ValueName: "STEiGER Replay"; \
    ValueData: """{app}\STEiGER Replay.exe"" --minimized"; \
    Flags: uninsdeletevalue; Tasks: launchatlogin

[Run]
Filename: "{app}\STEiGER Replay.exe"; Description: "Launch STEiGER Replay"; \
    Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Leave the user's clip directory (%USERPROFILE%\Videos\STEiGER Replay)
; untouched on uninstall — saved clips are user content.
; Remove only the app's own log + config dirs.
Type: filesandordirs; Name: "{localappdata}\STEiGER Replay\logs"
Type: dirifempty;     Name: "{localappdata}\STEiGER Replay"
