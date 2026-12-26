; Installer of the Windows command line version. iscc /DVersion=1.2.3 packaging\twintune.iss
; SPDX-License-Identifier: MIT
[Setup]
AppId={{6F0B2C5E-8C0B-4E55-9E5C-7C2A1B7D9E41}
AppName=Twintune (command line)
AppVersion={#Version}
AppPublisher=Twintune contributors
AppPublisherURL=https://github.com/angeloruggieri/twintune
DefaultDirName={autopf}\Twintune
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesEnvironment=yes
LicenseFile=..\LICENSE
OutputDir=..\build\packages
OutputBaseFilename=twintune-cli-{#Version}-windows-x64-setup
UninstallDisplayName=Twintune (command line)
WizardStyle=modern

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"

[Files]
Source: "..\build\Release\twintune.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

[Registry]
Root: HKCU; Subkey: "Environment"; ValueType: expandsz; ValueName: "Path"; ValueData: "{olddata};{app}"; Check: NotInPath

[Code]
function UserPath(): String;
begin
  if not RegQueryStringValue(HKCU, 'Environment', 'Path', Result) then Result := '';
end;

function NotInPath(): Boolean;
begin
  Result := Pos(';' + Uppercase(ExpandConstant('{app}')) + ';', ';' + Uppercase(UserPath()) + ';') = 0;
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
var P, D: String; I: Integer;
begin
  if Step <> usPostUninstall then Exit;
  P := ';' + UserPath() + ';'; D := ';' + ExpandConstant('{app}') + ';';
  I := Pos(Uppercase(D), Uppercase(P));
  if I = 0 then Exit;
  Delete(P, I, Length(D) - 1);
  RegWriteExpandStringValue(HKCU, 'Environment', 'Path', Copy(P, 2, Length(P) - 2));
end;
