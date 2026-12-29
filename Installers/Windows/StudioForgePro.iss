; Inno Setup 6 script. Run from the repository root after a Release build in .\build
[Setup]
AppId={{6A3B1B0C-5E0B-4B8E-9C57-2D8F6E1D7A41}
AppName=StudioForge Pro
AppVersion=0.1.0
AppPublisher=StudioForge
DefaultDirName={autopf}\StudioForge Pro
DefaultGroupName=StudioForge Pro
UninstallDisplayIcon={app}\StudioForge Pro.exe
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.14393
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SourceDir=..\..
SetupIconFile=Resources\Icon\StudioForgePro.ico
OutputDir=.
OutputBaseFilename=StudioForgePro-Windows-Setup

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"

[Files]
Source: "build\StudioForgePro_artefacts\Release\StudioForge Pro.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "LICENSES.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\StudioForge Pro"; Filename: "{app}\StudioForge Pro.exe"
Name: "{autodesktop}\StudioForge Pro"; Filename: "{app}\StudioForge Pro.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.sforge"; ValueType: string; ValueData: "StudioForgePro.Session"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\StudioForgePro.Session"; ValueType: string; ValueData: "StudioForge Pro Session"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\StudioForgePro.Session\DefaultIcon"; ValueType: string; ValueData: """{app}\StudioForge Pro.exe"",0"
Root: HKA; Subkey: "Software\Classes\StudioForgePro.Session\shell\open\command"; ValueType: string; ValueData: """{app}\StudioForge Pro.exe"" ""%1"""

[Run]
Filename: "{app}\StudioForge Pro.exe"; Description: "Start StudioForge Pro"; Flags: nowait postinstall skipifsilent
