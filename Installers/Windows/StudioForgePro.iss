; Inno Setup 6 script. Run from the repository root after a Release build in .\build
#ifndef AppVersion
  #error Pass the version, as in: ISCC /DAppVersion=1.2.3 Installers\Windows\StudioForgePro.iss
#endif
[Setup]
AppId={{6A3B1B0C-5E0B-4B8E-9C57-2D8F6E1D7A41}
AppName=581
AppVersion={#AppVersion}
VersionInfoVersion={#AppVersion}
CloseApplications=yes
AppPublisher=581
DefaultDirName={autopf}\581
DefaultGroupName=581
UninstallDisplayIcon={app}\581.exe
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.14393
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SourceDir=..\..
SetupIconFile=Resources\Icon\581.ico
OutputDir=.
OutputBaseFilename=581-Windows-Setup

[Tasks]
Name: desktopicon; Description: "Create desktop shortcuts"

[Files]
Source: "build\StudioForgePro_artefacts\Release\581.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "build\StudioForgeAmps_artefacts\Release\Standalone\581 Amps.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "build\StudioForgeAmps_artefacts\Release\VST3\581 Amps.vst3\*"; DestDir: "{autocf}\VST3\581 Amps.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "LICENSES.md"; DestDir: "{app}"; Flags: ignoreversion

; Tidy up after builds that used the app's first name
[InstallDelete]
Type: files; Name: "{app}\StudioForge Pro.exe"
Type: files; Name: "{autodesktop}\StudioForge Pro.lnk"
Type: files; Name: "{group}\StudioForge Pro.lnk"

[Icons]
Name: "{group}\581"; Filename: "{app}\581.exe"
Name: "{group}\581 Amps"; Filename: "{app}\581 Amps.exe"
Name: "{autodesktop}\581 Amps"; Filename: "{app}\581 Amps.exe"; Tasks: desktopicon
Name: "{autodesktop}\581"; Filename: "{app}\581.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.sforge"; ValueType: string; ValueData: "StudioForgePro.Session"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\StudioForgePro.Session"; ValueType: string; ValueData: "581 Session"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\StudioForgePro.Session\DefaultIcon"; ValueType: string; ValueData: """{app}\581.exe"",0"
Root: HKA; Subkey: "Software\Classes\StudioForgePro.Session\shell\open\command"; ValueType: string; ValueData: """{app}\581.exe"" ""%1"""

[Run]
Filename: "{app}\581.exe"; Description: "Start 581"; Flags: nowait postinstall skipifsilent
