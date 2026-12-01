; Inno Setup 6 script for TechieVideoEditor-Setup.exe
; Invoked automatically by tools/make_installer.ps1, or manually via:
;   iscc /DAppVersion=0.0.1 /DStageDir=..\build\win-stage tools\installer.iss

#ifndef AppVersion
  #define AppVersion "0.0.1"
#endif

#ifndef StageDir
  #define StageDir "..\build\win-stage"
#endif

#ifndef OutputDir
  #define OutputDir "..\build\installer"
#endif

[Setup]
AppId={{7E8B6E4A-5A91-4B8F-9C3D-2A8D1F6E0B42}
AppName=TechieVideoEditor
AppVersion={#AppVersion}
AppPublisher=TechieVideoEditor
DefaultDirName={autopf}\TechieVideoEditor
DefaultGroupName=TechieVideoEditor
DisableProgramGroupPage=yes
SetupIconFile=..\app\AppIcon.ico
UninstallDisplayIcon={app}\TechieVideoEditor.exe
OutputDir={#OutputDir}
OutputBaseFilename=TechieVideoEditor-Setup
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
PrivilegesRequiredOverridesAllowed=dialog

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\TechieVideoEditor"; Filename: "{app}\TechieVideoEditor.exe"
Name: "{autodesktop}\TechieVideoEditor"; Filename: "{app}\TechieVideoEditor.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\TechieVideoEditor.exe"; Description: "{cm:LaunchProgram,TechieVideoEditor}"; Flags: nowait postinstall skipifsilent
