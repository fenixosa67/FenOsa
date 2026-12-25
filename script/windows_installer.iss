; The setup of Feno for Windows: one window, no administrator rights. Built by script/build_installer.sh with Inno Setup 6.7 or newer.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
; The unpacked program: Feno.exe with everything that belongs next to it.
#ifndef Payload
  #define Payload "deployment\Feno"
#endif
#ifndef Packing
  #define Packing "lzma2/ultra64"
#endif

[Setup]
AppId={{BA1BC67A-5EE4-4D9F-9D8F-E46095A6ACFB}
AppName=Feno
AppVersion={#AppVersion}
AppVerName=Feno {#AppVersion}
AppPublisher=Feno
AppPublisherURL=https://github.com/fenixosa67/Feno-VPN-client
AppSupportURL=https://github.com/fenixosa67/Feno-VPN-client/issues
VersionInfoVersion={#AppVersion}.0
VersionInfoProductName=Feno
VersionInfoDescription=Установка Feno
VersionInfoCopyright=Throne and Feno contributors
SourceDir=..
OutputDir=.
OutputBaseFilename=Feno-Setup
SetupIconFile=res\FenOsa.ico
UninstallDisplayName=Feno
UninstallDisplayIcon={app}\Feno.exe
; Feno puts an update into its own folder, so the folder has to be one that the user may write to. That is why nobody is asked for
; administrator rights here, and why there is no choice of "for all users".
PrivilegesRequired=lowest
DefaultDirName={autopf}\Feno
DirExistsWarning=no
DisableDirPage=no
DisableProgramGroupPage=yes
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
SetupMutex=FenoSetup
CloseApplications=force
RestartApplications=no
; Uninstall removes the associations that Feno registers itself, so Explorer has to read them again.
ChangesAssociations=yes
Compression={#Packing}
SolidCompression=yes
LZMAUseSeparateProcess=yes
; script/installer_art.py draws the pictures.
WizardStyle=modern dark polar hidebevels
WizardBackImageFile=res\installer\windows-596.png,res\installer\windows-796.png,res\installer\windows-994.png,res\installer\windows-1272.png
WizardBackColor=#11162a
WizardImageFile=
WizardSmallImageFile=

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[Messages]
SetupAppTitle=Установка Feno
SetupWindowTitle=Установка Feno
UninstallAppTitle=Удаление Feno
UninstallAppFullTitle=Удаление Feno
ConfirmUninstall=Удалить Feno с этого компьютера?
UninstalledAll=Feno удалена.
SelectDirBrowseLabel=Папка программы
DiskSpaceMBLabel=Займёт на диске: [mb] МБ
ExitSetupTitle=Прервать установку?
ExitSetupMessage=Feno ещё не установлена.%n%nПрервать установку?

[CustomMessages]
Heading=Установка Feno %1
Intro=VPN-клиент для ваших подписок. Права администратора не нужны.
ChangeFolder=Изменить…
DesktopShortcut=Создать ярлык на рабочем столе
Install=Установить
Installing=Устанавливаем Feno…
InstallingHint=Обычно это занимает меньше минуты.
Ready=Feno установлена
ReadyHint=Новые версии Feno предложит сама. Удалить её можно в «Параметрах» Windows или файлом «Удалить Feno» в папке программы.
Open=Открыть Feno
Finish=Готово
UninstallShortcut=Удалить Feno
NoRights=В папку «%1» нельзя записать без прав администратора.%n%nВыберите другую папку: туда Feno сможет ставить и обновления.
DataTitle=Удалить ещё и подписки с настройками?
DataText=Если собираетесь поставить Feno снова, оставьте их: новая установка их подхватит.
DataKeep=Оставить
DataDelete=Удалить всё

[Files]
Source: "{#Payload}\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Feno"; Filename: "{app}\Feno.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\Feno"; Filename: "{app}\Feno.exe"; WorkingDir: "{app}"; Comment: "{cm:Open}"; Check: WantsDesktopShortcut
Name: "{app}\{cm:UninstallShortcut}"; Filename: "{uninstallexe}"

[Registry]
; From this Feno knows that it is an installed copy, see UrlScheme_AutoRegisterByDefault.
Root: HKA; Subkey: "Software\FenOsa"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey

[UninstallRun]
; Takes back what Feno has set up in Windows: the autostart, a proxy that leads nowhere, the task and the protected copy of the core.
; Only the last one needs administrator rights, and Windows asks for them only if it is there.
Filename: "{app}\Feno.exe"; Parameters: "--elevated-helper uninstall"; Flags: runhidden waituntilterminated; RunOnceId: "TakeBack"

[UninstallDelete]
; An update that Feno has installed itself may have brought files that this setup does not know.
Type: filesandordirs; Name: "{app}\rule-sets"
Type: filesandordirs; Name: "{app}\.fenosa-update-*"
Type: files; Name: "{app}\Feno.exe"
Type: files; Name: "{app}\FenoCore.exe"
Type: files; Name: "{app}\FenoCore.signed"
Type: files; Name: "{app}\libcronet.dll"
Type: files; Name: "{app}\NOTICE.md"
Type: files; Name: "{app}\LICENSE.txt"
Type: dirifempty; Name: "{app}"

[Code]
const
  WM_ENDSESSION = $0016;
  ENDSESSION_CLOSEAPP = 1;
  FarewellMs = 15000;
  StepMs = 250;

var
  DesktopShortcut, OpenNow: TNewCheckBox;
  Heading, Intro, Installing, InstallingHint: TNewStaticText;
  IsDeletingData: Boolean;

function EnumWindows(Callback: Longword; Param: Longword): Boolean; external 'EnumWindows@user32.dll stdcall';
function GetWindowThreadProcessId(Wnd: HWND; var ProcessId: DWORD): DWORD; external 'GetWindowThreadProcessId@user32.dll stdcall';

{ ---- The running copy ---- }

function AskWindow(Wnd: HWND; Param: Longword): Integer;
var
  Owner: DWORD;
begin
  Owner := 0;
  GetWindowThreadProcessId(Wnd, Owner);
  if Owner = DWORD(Param) then
    SendNotifyMessage(Wnd, WM_ENDSESSION, 1, ENDSESSION_CLOSEAPP);
  Result := 1;
end;

{ What runs from this folder, and only from it: another copy may be running from a folder of its own. }
function VisitCopies(const Home: String; IsAsking, IsEnding: Boolean): Integer;
var
  Locator, Service, Found, Running: Variant;
  Path: String;
  Callback: Longword;
  I, Pid: Integer;
begin
  Result := 0;
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Found := Service.ExecQuery('SELECT * FROM Win32_Process WHERE Name = ''Feno.exe'' OR Name = ''FenoCore.exe''');
    if IsAsking and (Found.Count > 0) then
      Callback := CreateCallback(@AskWindow);
    for I := 0 to Found.Count - 1 do
    begin
      Running := Found.ItemIndex(I);
      if VarIsNull(Running.ExecutablePath) then
        Continue;
      { Through a variable: Pascal Script does not turn a Variant into a String parameter. }
      Path := Running.ExecutablePath;
      if Pos(Lowercase(AddBackslash(Home)), Lowercase(Path)) <> 1 then
        Continue;
      Result := Result + 1;
      if IsAsking then
      begin
        Pid := Running.ProcessId;
        EnumWindows(Callback, Pid);
      end;
      if IsEnding then
        Running.Terminate(0);
    end;
  except
    Log('Could not look for a running Feno: ' + GetExceptionMessage);
  end;
end;

{ It is told what Windows tells every program at the end of a session: then it disconnects and gives the system its proxy back.
  Ended by force it would leave the computer without the internet, so that is only for one that does not listen. }
procedure StopThisCopy(const Home: String);
var
  Waited: Integer;
begin
  if VisitCopies(Home, True, False) = 0 then
    Exit;
  Waited := 0;
  while Waited < FarewellMs do
  begin
    Sleep(StepMs);
    Waited := Waited + StepMs;
    if VisitCopies(Home, False, False) = 0 then
      Exit;
  end;
  Log('Feno does not end by itself');
  if VisitCopies(Home, False, True) > 0 then
    Sleep(1000);
end;

{ ---- Setup ---- }

function WantsDesktopShortcut: Boolean;
begin
  Result := DesktopShortcut.Checked;
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, 'DesktopShortcut', IntToStr(Ord(DesktopShortcut.Checked)));
end;

function NewText(const Page: TWinControl; const Words: String; Top, Size: Integer): TNewStaticText;
begin
  Result := TNewStaticText.Create(WizardForm);
  Result.Parent := Page;
  Result.Font.Size := Size;
  if Size > 12 then
    Result.Font.Name := 'Segoe UI Semibold';
  Result.Caption := Words;
  Result.Left := 0;
  Result.Top := ScaleY(Top);
end;

function NewCheckBox(const Page: TWinControl; const Words: String; Left, Top, Width: Integer): TNewCheckBox;
begin
  Result := TNewCheckBox.Create(WizardForm);
  Result.Parent := Page;
  Result.Caption := Words;
  Result.Font.Size := 10;
  Result.SetBounds(Left, ScaleY(Top), Width, ScaleY(24));
end;

{ All pages share the picture with the name of the program at the top left. Their own part begins below it. }
procedure InitializeWizard;
var
  Wide: Integer;
begin
  with WizardForm do
  begin
    CancelButton.SetBounds(ClientWidth - ScaleX(36 + 96), ClientHeight - ScaleY(28 + 24), ScaleX(96), ScaleY(28));
    NextButton.SetBounds(CancelButton.Left - ScaleX(10 + 128), CancelButton.Top, ScaleX(128), CancelButton.Height);
    BackButton.SetBounds(NextButton.Left - ScaleX(10 + 96), CancelButton.Top, ScaleX(96), CancelButton.Height);

    MainPanel.Hide;
    { The pages lie above the buttons and would cover their upper edge. }
    OuterNotebook.Height := CancelButton.Top - ScaleY(8) - OuterNotebook.Top;
    InnerNotebook.SetBounds(ScaleX(36), ScaleY(104), OuterNotebook.ClientWidth - ScaleX(72), OuterNotebook.ClientHeight - ScaleY(104));
    Wide := InnerNotebook.ClientWidth;

    SelectDirBitmapImage.Hide;
    SelectDirLabel.Hide;
    Heading := NewText(SelectDirPage, FmtMessage(CustomMessage('Heading'), ['{#AppVersion}']), 0, 18);
    Intro := NewText(SelectDirPage, CustomMessage('Intro'), 38, 10);
    SelectDirBrowseLabel.SetBounds(0, ScaleY(90), Wide, SelectDirBrowseLabel.Height);
    DirBrowseButton.Caption := CustomMessage('ChangeFolder');
    DirBrowseButton.SetBounds(Wide - ScaleX(104), ScaleY(111), ScaleX(104), ScaleY(28));
    DirEdit.SetBounds(0, DirBrowseButton.Top + (DirBrowseButton.Height - DirEdit.Height) div 2, DirBrowseButton.Left - ScaleX(10), DirEdit.Height);
    DiskSpaceLabel.SetBounds(0, ScaleY(146), Wide, DiskSpaceLabel.Height);
    DesktopShortcut := NewCheckBox(SelectDirPage, CustomMessage('DesktopShortcut'), 0, 186, Wide);
    { For an unattended setup: /DESKTOPSHORTCUT=0 }
    DesktopShortcut.Checked := ExpandConstant('{param:DESKTOPSHORTCUT|' + GetPreviousData('DesktopShortcut', '1') + '}') <> '0';

    Installing := NewText(InstallingPage, CustomMessage('Installing'), 0, 18);
    InstallingHint := NewText(InstallingPage, CustomMessage('InstallingHint'), 38, 10);
    ProgressGauge.SetBounds(0, ScaleY(96), Wide, ScaleY(8));
    StatusLabel.SetBounds(0, ScaleY(116), Wide, StatusLabel.Height);
    FilenameLabel.Hide;

    WizardBitmapImage2.Hide;
    FinishedHeadingLabel.Font.Name := 'Segoe UI Semibold';
    FinishedHeadingLabel.Font.Size := 18;
    FinishedHeadingLabel.SetBounds(ScaleX(36), ScaleY(104), Wide, ScaleY(36));
    FinishedLabel.Font.Size := 10;
    FinishedLabel.SetBounds(ScaleX(36), ScaleY(142), Wide, ScaleY(48));
    { Not an entry in the section Run: its list is not drawn right on a picture. }
    OpenNow := NewCheckBox(FinishedPage, CustomMessage('Open'), ScaleX(36), 206, Wide);
    OpenNow.Checked := True;
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  with WizardForm do
    case CurPageID of
      wpSelectDir:
        begin
          NextButton.Caption := CustomMessage('Install');
          ActiveControl := NextButton;
        end;
      wpFinished:
        begin
          FinishedHeadingLabel.Caption := CustomMessage('Ready');
          FinishedLabel.Caption := CustomMessage('ReadyHint');
          NextButton.Caption := CustomMessage('Finish');
          ActiveControl := NextButton;
          { There is nothing left to cancel. }
          NextButton.Left := CancelButton.Left + CancelButton.Width - NextButton.Width;
        end;
    end;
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
  Code: Integer;
begin
  Result := True;
  if (CurPageID = wpFinished) and OpenNow.Checked and not WizardSilent then
    ExecAsOriginalUser(ExpandConstant('{app}\Feno.exe'), '', ExpandConstant('{app}'), SW_SHOWNORMAL, ewNoWait, Code);
  if CurPageID <> wpSelectDir then
    Exit;
  Folder := RemoveBackslashUnlessRoot(WizardDirValue);
  { The files are many: they do not belong among those of somebody else. }
  if CompareText(ExtractFileName(Folder), 'Feno') <> 0 then
  begin
    Folder := AddBackslash(Folder) + 'Feno';
    WizardForm.DirEdit.Text := Folder;
  end;
  Result := CanWriteTo(Folder);
  if not Result then
    SuppressibleMsgBox(FmtMessage(CustomMessage('NoRights'), [Folder]), mbError, MB_OK, IDOK);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  StopThisCopy(WizardDirValue);
end;

{ ---- Uninstall ---- }

{ The program writes these keys itself. One that starts another copy belongs to that copy. }
function RemoveOwnClass(const Name: String): Boolean;
var
  Key, Command: String;
begin
  Key := 'Software\Classes\' + Name;
  Result := RegQueryStringValue(HKEY_CURRENT_USER, Key + '\shell\open\command', '', Command) and
    (Pos(Lowercase(ExpandConstant('{app}\Feno.exe')), Lowercase(Command)) > 0);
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
  RemoveOwnClass('Applications\Feno.exe');
  if not RemoveOwnClass('FenOsa.Config') then
    Exit;
  RemoveOpenWith('.json');
  RemoveOpenWith('.conf');
  RemoveOpenWith('.yaml');
  RemoveOpenWith('.yml');
end;

{ Written with administrator rights only, so removing the program for one user may leave them. }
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

{ The user may have made the shortcut later in the settings of Feno, or given it another name. }
procedure RemoveDesktopShortcuts;
var
  Shell, Desktop, Shortcut: Variant;
  Folder, Target: String;
  Found: TFindRec;
begin
  Folder := ExpandConstant('{userdesktop}');
  if not FindFirst(Folder + '\*.lnk', Found) then
    Exit;
  { Not WScript.Shell: it knows only names in the language of the system. }
  try
    Shell := CreateOleObject('Shell.Application');
    Desktop := Shell.NameSpace(Folder);
    repeat
      try
        Shortcut := Desktop.ParseName(Found.Name);
        Shortcut := Shortcut.GetLink;
        Target := Shortcut.Path;
        if CompareText(Target, ExpandConstant('{app}\Feno.exe')) = 0 then
          DeleteFile(Folder + '\' + Found.Name);
      except
        Log('Could not read ' + Found.Name + ': ' + GetExceptionMessage);
      end;
    until not FindNext(Found);
  except
    Log('Could not look at the shortcuts: ' + GetExceptionMessage);
  end;
  FindClose(Found);
end;

procedure DeleteData;
begin
  DelTree(ExpandConstant('{localappdata}\FenOsa\config'), True, True, True);
  RemoveDir(ExpandConstant('{localappdata}\FenOsa'));
  DelTree(ExpandConstant('{userappdata}\FenOsa'), True, True, True);
end;

function WantsNoData: Boolean;
var
  Labels: TArrayOfString;
begin
  Labels := [CustomMessage('DataKeep'), CustomMessage('DataDelete')];
  { A silent removal keeps the data: programs that update others remove them first. }
  Result := SuppressibleTaskDialogMsgBox(CustomMessage('DataTitle'), CustomMessage('DataText'), mbConfirmation, MB_YESNO, Labels, 0, IDYES) = IDNO;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    IsDeletingData := WantsNoData;
    StopThisCopy(ExpandConstant('{app}'));
    RemoveAssociations;
    RemoveDesktopShortcuts;
    RemoveCrashDumps('Feno.exe');
    RemoveCrashDumps('FenoCore.exe');
  end
  else if (CurUninstallStep = usPostUninstall) and IsDeletingData then
    DeleteData;
end;
