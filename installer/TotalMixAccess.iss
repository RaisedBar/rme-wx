; Inno Setup script for the Windows installer of TotalMix Access.
;
; Build it with tools\make-installer.ps1, or by hand:
;   ISCC.exe /DAppVersion=0.3.0 /DBinDir=<folder with TotalMixAccess.exe> installer\TotalMixAccess.iss
;
; BinDir may hold a static build (CMake, as on GitHub: the exe and nvdaControllerClient.dll only) or
; a dynamic one (Visual Studio with vcpkg: the wxWidgets, image library and C++ runtime DLLs too).
; Files a build does not have are skipped.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef BinDir
  #define BinDir "..\bin\x64\Release"
#endif
#ifndef OutputDir
  #define OutputDir "..\bin\installer"
#endif

[Setup]
AppId={{4973328C-5E1F-47F3-94E4-3E559586F276}
AppName=TotalMix Access
AppVersion={#AppVersion}
AppVerName=TotalMix Access {#AppVersion}
AppPublisher=Raised Bar
AppPublisherURL=https://github.com/RaisedBar/rme-wx
DefaultDirName={autopf}\TotalMix Access
DefaultGroupName=TotalMix Access
DisableProgramGroupPage=yes
; Installs for the current user without asking for administrator rights; the first page offers
; installing for all users instead.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
LicenseFile=..\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=TotalMixAccess-{#AppVersion}-setup
UninstallDisplayIcon={app}\TotalMixAccess.exe
UninstallDisplayName=TotalMix Access
; Closes a running TotalMix Access before replacing its files, and starts it again afterwards.
CloseApplications=yes
RestartApplications=yes
WizardStyle=modern
Compression=lzma2
SolidCompression=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Put a shortcut to TotalMix Access on the desktop"; GroupDescription: "Shortcuts:"; Flags: unchecked
Name: "jaws"; Description: "Copy the JAWS settings and scripts for TotalMix Access into your JAWS settings folders. Files already there are kept"; GroupDescription: "JAWS:"; Check: JawsSettingsExist

[Files]
Source: "{#BinDir}\TotalMixAccess.exe"; DestDir: "{app}"; Flags: ignoreversion
; NVDA's controller client: NVDA speaks through it while the app is in the background.
Source: "{#BinDir}\nvdaControllerClient.dll"; DestDir: "{app}"; Flags: ignoreversion
; Only in a dynamic build. F1 help's web view, then what the exe links to.
Source: "{#BinDir}\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\wxbase333u_vc_x64_custom.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\wxbase333u_xml_vc_x64_custom.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\wxmsw333u_core_vc_x64_custom.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\wxmsw333u_webview_vc_x64_custom.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\z.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\pcre2-16.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\libexpat.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\jpeg62.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\libpng16.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\tiff.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\liblzma.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\libwebp.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\libwebpdecoder.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\libwebpdemux.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\libsharpyuv.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; The Visual C++ runtime, app-local.
Source: "{#BinDir}\msvcp140.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\msvcp140_1.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\msvcp140_2.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\vcruntime140.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BinDir}\vcruntime140_1.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; Documents and the JAWS files, kept in the program folder for copying by hand.
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\third_party\nvda-controller-client\license.txt"; DestDir: "{app}"; DestName: "nvdaControllerClient license.txt"; Flags: ignoreversion
Source: "..\jaws\TotalMixAccess.jcf"; DestDir: "{app}\jaws"; Flags: ignoreversion
Source: "..\jaws\TotalMixAccess.jkm"; DestDir: "{app}\jaws"; Flags: ignoreversion
Source: "..\jaws\TotalMixAccess.jss"; DestDir: "{app}\jaws"; Flags: ignoreversion
Source: "..\jaws\TotalMixAccess.jsb"; DestDir: "{app}\jaws"; Flags: ignoreversion

[Icons]
Name: "{group}\TotalMix Access"; Filename: "{app}\TotalMixAccess.exe"
Name: "{group}\TotalMix Access README"; Filename: "{app}\README.md"
Name: "{autodesktop}\TotalMix Access"; Filename: "{app}\TotalMixAccess.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\TotalMixAccess.exe"; Description: "Start TotalMix Access"; Flags: nowait postinstall skipifsilent

[Code]
const
  JawsFileCount = 4;

var
  JawsCopied, JawsKept: String;

function JawsRoot: String;
begin
  Result := ExpandConstant('{userappdata}\Freedom Scientific\JAWS');
end;

function JawsSettingsExist: Boolean;
begin
  Result := DirExists(JawsRoot);
end;

function JawsFileName(I: Integer): String;
begin
  case I of
    0: Result := 'TotalMixAccess.jcf';
    1: Result := 'TotalMixAccess.jkm';
    2: Result := 'TotalMixAccess.jss';
  else
    Result := 'TotalMixAccess.jsb';
  end;
end;

// Copies the four files into one JAWS settings folder, such as ...\JAWS\2027\Settings\enu.
// A file already there may hold the user's own changes, so it is kept and reported.
procedure CopyJawsFilesTo(Dir: String);
var
  I: Integer;
  Dest: String;
begin
  for I := 0 to JawsFileCount - 1 do
  begin
    Dest := Dir + '\' + JawsFileName(I);
    if FileExists(Dest) then
      JawsKept := JawsKept + Dest + #13#10
    else if FileCopy(ExpandConstant('{app}\jaws\') + JawsFileName(I), Dest, True) then
      JawsCopied := JawsCopied + Dest + #13#10;
  end;
end;

function IsSubfolder(const F: TFindRec): Boolean;
begin
  Result := ((F.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0) and (F.Name <> '.') and (F.Name <> '..');
end;

// Every language folder of every JAWS version: JAWS\<version>\Settings\<language>.
procedure CopyJawsFiles;
var
  Version, Language: TFindRec;
  Settings: String;
begin
  if FindFirst(JawsRoot + '\*', Version) then
  try
    repeat
      if IsSubfolder(Version) then
      begin
        Settings := JawsRoot + '\' + Version.Name + '\Settings';
        if FindFirst(Settings + '\*', Language) then
        try
          repeat
            if IsSubfolder(Language) then CopyJawsFilesTo(Settings + '\' + Language.Name);
          until not FindNext(Language);
        finally
          FindClose(Language);
        end;
      end;
    until not FindNext(Version);
  finally
    FindClose(Version);
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Msg: String;
begin
  if (CurStep <> ssPostInstall) or not WizardIsTaskSelected('jaws') then Exit;
  CopyJawsFiles;
  if JawsCopied <> '' then
    Msg := 'Copied the JAWS files for TotalMix Access to:' + #13#10 + JawsCopied
  else
    Msg := 'No JAWS settings folder was found, so no JAWS files were copied.' + #13#10;
  if JawsKept <> '' then
    Msg := Msg + #13#10 + 'These were already there and were left as they are. If they are from an older ' +
      'version, replace them with the ones in ' + ExpandConstant('{app}\jaws') + ', or add the new lines to them:' + #13#10 +
      JawsKept;
  Msg := Msg + #13#10 + 'Restart JAWS, or switch away from TotalMix Access and back, to load them.';
  Log(Msg);
  if not WizardSilent then MsgBox(Msg, mbInformation, MB_OK);
end;
