; The Windows installer, made with Inno Setup (https://jrsoftware.org/isinfo.php) by the CI on a version tag:
;   ISCC.exe /DMyAppVersion=1.2.3 /DDistDir=dist assets\windows\Trak92.iss      ->  Trak92-Setup.exe in the repository's top folder
; DistDir holds trak92.exe, SDL2.dll and the other DLLs it needs, the manual and the licence.
#define MyAppName "Trak92"
#define MyAppPublisher "Martin Curkovic"
#define MyAppExeName "trak92.exe"
#ifndef DistDir
#define DistDir "..\..\dist"
#endif

[Setup]
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppId={{6F0B8A52-3C41-4D7E-9B6A-7A2D5E91C0F4}
; trak92.exe is a 64-bit (x86-64) program, built with MSYS2 MINGW64: the installer runs only on a 64-bit Windows (x64, or Arm Windows, which runs x64 programs), and installs in 64-bit mode,
; which makes {autopf} "C:\Program Files" (not "Program Files (x86)", where a 32-bit installer would put it).
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
OutputBaseFilename=Trak92-Setup
OutputDir=..\..
Compression=lzma
SolidCompression=yes
LicenseFile=..\..\LICENSE
SetupIconFile=trak92.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
DisableProgramGroupPage=yes

[Files]
Source: "{#DistDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional shortcuts:"

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{#MyAppName} Manual"; Filename: "{app}\Trak92-Manual.html"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch Trak92"; Flags: nowait postinstall skipifsilent
