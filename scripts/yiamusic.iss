; yiamusic Inno Setup 6 installer script
; Usage (normally via scripts/build_installer.ps1):
;   ISCC.exe /DSourceDir="...\build\release_pkg\yiamusic" /DMyVersion=1.1.1 /DMyVersionNumeric=1.1.1.0 /DOutputDir="...\dist" scripts\yiamusic.iss

#ifndef MyAppName
  #define MyAppName "yiamusic"
#endif
#ifndef MyVersion
  #define MyVersion "1.1.1"
#endif
#ifndef MyVersionNumeric
  #define MyVersionNumeric "1.1.1.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\release_pkg\yiamusic"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

[Setup]
AppId={{82D3E7B7-F883-4AFA-9CDD-CD9383EBC473}
AppName={#MyAppName}
AppVersion={#MyVersion}
AppVerName={#MyAppName} {#MyVersion}
AppPublisher=yiamusic
DefaultDirName={localappdata}\Programs\yiamusic
DefaultGroupName=yiamusic
DisableProgramGroupPage=yes
UsePreviousAppDir=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir={#OutputDir}
OutputBaseFilename=yiamusic-{#MyVersion}-setup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
SetupIconFile=..\src\yiamusic_icon.ico
UninstallDisplayIcon={app}\yiamusic.exe
UninstallDisplayName={#MyAppName} {#MyVersion}
VersionInfoVersion={#MyVersionNumeric}
VersionInfoProductName={#MyAppName}
VersionInfoProductVersion={#MyVersion}
VersionInfoDescription={#MyAppName} installer
VersionInfoCompany=yiamusic
SetupLogging=yes
CloseApplications=yes
RestartApplications=no
ChangesAssociations=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked

[Files]
; Keep the user's yiamusic.ini on upgrade. Everything else is replaced.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "yiamusic.ini"
Source: "{#SourceDir}\yiamusic.ini"; DestDir: "{app}"; Flags: onlyifdoesntexist

[Dirs]
; The player writes settings/playlist next to the exe; keep that writable.
Name: "{app}"; Permissions: users-modify
Name: "{app}\music"; Permissions: users-modify

[Icons]
Name: "{autoprograms}\yiamusic"; Filename: "{app}\yiamusic.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\yiamusic"; Filename: "{app}\yiamusic.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\yiamusic.exe"; Description: "Launch yiamusic"; Flags: nowait postinstall skipifsilent
