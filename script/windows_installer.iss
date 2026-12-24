#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppVersionMajor
  #define AppVersionMajor "0"
#endif
#ifndef AppVersionMinor
  #define AppVersionMinor "0"
#endif
#ifndef AppVersionPatch
  #define AppVersionPatch "0"
#endif
#ifndef AppVersionBuild
  #define AppVersionBuild "0"
#endif

[Setup]
AppId={{BA1BC67A-5EE4-4D9F-9D8F-E46095A6ACFB}
AppName=FenOsa
AppVersion={#AppVersion}
AppVerName=FenOsa {#AppVersion}
AppPublisher=FenOsa
VersionInfoVersion={#AppVersionMajor}.{#AppVersionMinor}.{#AppVersionPatch}.{#AppVersionBuild}
VersionInfoProductName=FenOsa
VersionInfoDescription=FenOsa Setup
VersionInfoCopyright=Throne and FenOsa contributors
SourceDir=..
OutputDir=deployment
OutputBaseFilename=FenOsaSetup
SetupIconFile=res\FenOsa.ico
UninstallDisplayName=FenOsa
UninstallDisplayIcon={app}\FenOsa.exe
WizardStyle=modern
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
; For one user it is {localappdata}\FenOsa: the settings live in there too.
DefaultDirName={code:UsualFolder}
DirExistsWarning=no
DisableProgramGroupPage=yes
ArchitecturesInstallIn64BitMode=win64
CloseApplications=force
RestartApplications=no
; Uninstall removes the associations FenOsa registers at runtime, so Explorer has to reload them.
ChangesAssociations=yes
Compression=lzma2/ultra64
SolidCompression=yes
LZMAUseSeparateProcess=yes
LZMANumBlockThreads=4
; The default block is 4x the dictionary (256 MB), which would leave two of the four threads idle.
LZMABlockSize=118784

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[Messages]
SelectDirBrowseLabel=Нажмите «Далее», чтобы продолжить. Если папка называется не FenOsa, внутри неё будет создана папка FenOsa: при удалении программы удаляется только она.

[CustomMessages]
NoRights=Нет прав на установку в папку «%1».%n%nВыберите другую папку или запустите установку заново и выберите установку для всех пользователей.
DeleteData=Удалить также ваши подписки, серверы, настройки и журнал FenOsa?%n%nНажмите «Нет», если собираетесь поставить FenOsa снова.

[Files]
Source: "deployment\windows-amd64\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion; Check: IsX64OS; MinVersion: 10.0.17763
Source: "deployment\windowslegacy-amd64\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion; Check: IsX64OS; OnlyBelowVersion: 10.0.17763
Source: "deployment\windows-arm64\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion; Check: IsArm64
Source: "deployment\windowslegacy-386\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion; Check: IsX86OS
Source: "deployment\windows-amd64\rule-sets\*"; DestDir: "{app}\rule-sets"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\FenOsa"; Filename: "{app}\FenOsa.exe"
Name: "{autodesktop}\FenOsa"; Filename: "{app}\FenOsa.exe"

[Registry]
Root: HKA; Subkey: "Software\FenOsa"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey

[Run]
Filename: "{app}\FenOsa.exe"; Description: "{cm:LaunchProgram,FenOsa}"; Flags: postinstall nowait skipifsilent

[UninstallRun]
; Removes this user's elevated-core task and protected FenOsaCore copy; asks for UAC only when there is one.
Filename: "{app}\FenOsa.exe"; Parameters: "--elevated-helper uninstall"; Flags: runhidden waituntilterminated; RunOnceId: "RevokeCoreElevation"

[Code]
var
  IsDeletingData: Boolean;

function UsualFolder(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{autopf}\FenOsa')
  else
    Result := ExpandConstant('{localappdata}\FenOsa');
end;

function CanWriteTo(const Folder: String): Boolean;
var
  Trial: String;
  IsNew: Boolean;
begin
  IsNew := not DirExists(Folder);
  Trial := AddBackslash(Folder) + '.fenosa-write-test';
  Result := ForceDirectories(Folder) and SaveStringToFile(Trial, '', False);
  DeleteFile(Trial);
  if IsNew then
    RemoveDir(Folder);
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Folder: String;
begin
  Result := True;
  if CurPageID <> wpSelectDir then
    Exit;
  Folder := RemoveBackslashUnlessRoot(WizardDirValue);
  // Removing the program may delete <folder>\config, so it has to have a folder of its own.
  if CompareText(ExtractFileName(Folder), 'FenOsa') <> 0 then
  begin
    Folder := AddBackslash(Folder) + 'FenOsa';
    WizardForm.DirEdit.Text := Folder;
  end;
  Result := IsAdminInstallMode or CanWriteTo(Folder);
  if not Result then
    SuppressibleMsgBox(FmtMessage(CustomMessage('NoRights'), [Folder]), mbError, MB_OK, IDOK);
end;

// Only the copy that is being removed: another one may be running from a folder of its own.
procedure StopThisCopy;
var
  Locator, Service, Found, Running: Variant;
  Home, Path: String;
  I, Stopped: Integer;
begin
  Home := Lowercase(AddBackslash(ExpandConstant('{app}')));
  Stopped := 0;
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Found := Service.ExecQuery('SELECT * FROM Win32_Process WHERE Name = ''FenOsa.exe'' OR Name = ''FenOsaCore.exe''');
    for I := 0 to Found.Count - 1 do
    begin
      Running := Found.ItemIndex(I);
      if VarIsNull(Running.ExecutablePath) then
        Continue;
      // Through a variable: Pascal Script does not turn a Variant into a String parameter.
      Path := Running.ExecutablePath;
      if Pos(Home, Lowercase(Path)) <> 1 then
        Continue;
      Running.Terminate(0);
      Stopped := Stopped + 1;
    end;
  except
    Log('Could not stop FenOsa: ' + GetExceptionMessage);
  end;
  if Stopped > 0 then
    Sleep(1000);
end;

// The program writes these keys itself. One that starts another copy belongs to that copy.
function RemoveOwnClass(const Name: String): Boolean;
var
  Key, Command: String;
begin
  Key := 'Software\Classes\' + Name;
  Result := RegQueryStringValue(HKEY_CURRENT_USER, Key + '\shell\open\command', '', Command) and
    (Pos(Lowercase(ExpandConstant('{app}\FenOsa.exe')), Lowercase(Command)) > 0);
  if Result then
    RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER, Key);
end;

procedure RemoveOpenWith(const Ending: String);
begin
  RegDeleteValue(HKEY_CURRENT_USER, 'Software\Classes\' + Ending + '\OpenWithProgids', 'FenOsa.Config');
end;

procedure RemoveAssociations;
begin
  RemoveOwnClass('fenosa');
  RemoveOwnClass('Applications\FenOsa.exe');
  if not RemoveOwnClass('FenOsa.Config') then
    Exit;
  RemoveOpenWith('.json');
  RemoveOpenWith('.conf');
  RemoveOpenWith('.yaml');
  RemoveOpenWith('.yml');
end;

// Written with administrator rights only, so removing the program for one user may leave them.
procedure RemoveCrashDumps(const Name: String);
var
  Key, Folder: String;
begin
  Key := 'SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\' + Name;
  if not RegQueryStringValue(HKEY_LOCAL_MACHINE, Key, 'DumpFolder', Folder) then
    Exit;
  Folder := Lowercase(AddBackslash(Folder));
  if (Pos(Lowercase(AddBackslash(ExpandConstant('{app}'))), Folder) = 1) or
     (Pos(Lowercase(ExpandConstant('{localappdata}\FenOsa\')), Folder) = 1) then
    RegDeleteKeyIncludingSubkeys(HKEY_LOCAL_MACHINE, Key);
end;

procedure DeleteData;
var
  App: String;
begin
  App := ExpandConstant('{app}');
  if FileExists(App + '\config\fenosa.db') then
    DelTree(App + '\config', True, True, True);
  // Where the settings are when the program's own folder is read-only.
  DelTree(ExpandConstant('{localappdata}\FenOsa\config'), True, True, True);
  RemoveDir(ExpandConstant('{localappdata}\FenOsa'));
  DelTree(ExpandConstant('{userappdata}\FenOsa'), True, True, True);
  RemoveDir(App);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    StopThisCopy;
    RemoveAssociations;
    RemoveCrashDumps('FenOsa.exe');
    RemoveCrashDumps('FenOsaCore.exe');
    // A silent removal keeps the data: programs that update others remove them first.
    IsDeletingData := SuppressibleMsgBox(CustomMessage('DeleteData'), mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES;
  end
  else if (CurUninstallStep = usPostUninstall) and IsDeletingData then
    DeleteData;
end;
