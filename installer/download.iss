// Gets what the pages chose, one file after the other, once the app itself is installed. A file is
// checked first and then moved to its place, so what is finished stays finished.
var
  DownloadPage: TOutputProgressWizardPage;
  StopButton: TNewButton;
  StopPressed: Boolean;
  Current: Integer;             // of Downloads
  DoneOfCurrent, DoneBefore, Total: Double;  // megabytes

procedure StopClicked(Sender: TObject);
begin
  StopPressed := MsgBox('Stop the download? Sinter can''t add songs until it has its models. Run this setup again to get the rest.',
    mbConfirmation, MB_YESNO) = IDYES;
end;

procedure MakeDownloadPage;
begin
  DownloadPage := CreateOutputProgressPage('Downloading', 'You can keep using your PC while this runs.');
  StopButton := TNewButton.Create(DownloadPage);
  StopButton.Parent := DownloadPage.Surface;
  StopButton.Caption := 'Stop';
  StopButton.Width := ScaleX(90);
  StopButton.Height := WizardForm.NextButton.Height;
  StopButton.Top := DownloadPage.ProgressBar.Top + DownloadPage.ProgressBar.Height + ScaleY(16);
  StopButton.OnClick := @StopClicked;
end;

procedure ShowWork(What: String);
begin
  DownloadPage.SetText(What, 'Total: ' + SizeText(DoneBefore + DoneOfCurrent) + ' of ' + SizeText(Total));
end;

function OnProgress(const Url, FileName: String; const Progress, ProgressMax: Int64): Boolean;
var
  Here, Before: Double;
begin
  Here := Progress;
  Here := DoneOfCurrent + Here / 1000000;
  Before := DoneBefore;
  DownloadPage.SetText(Downloads[Current].Name + ': ' + SizeText(Here) + ' of ' + SizeText(Megabytes(Current)),
    'Total: ' + SizeText(Before + Here) + ' of ' + SizeText(Total));
  DownloadPage.SetProgress(Round((Before + Here) / Total * 1000), 1000);  // also lets the Stop button work
  Result := not StopPressed;
end;

procedure MoveTo(Source, Target: String);
begin
  DeleteFile(Target);
  if not RenameFile(Source, Target) then
    RaiseException('Could not write ' + Target + '. Is the drive full?');
end;

// Downloads the current one's files to the temporary folder and puts the models in their place.
procedure GetFiles;
var
  I: Integer;
begin
  for I := 0 to GetArrayLength(Files) - 1 do begin
    if Files[I].Download <> Current then
      Continue;
    if not (Files[I].IsModel and ModelThere(WizardDirValue, Files[I].Name, Round(Files[I].Bytes))) and
       not (not Files[I].IsModel and FileExists(ExpandConstant('{tmp}\') + Files[I].Name)) then begin
      DownloadTemporaryFile(Files[I].Url, Files[I].Name, Files[I].Sha, @OnProgress);
      if Files[I].IsModel then
        MoveTo(ExpandConstant('{tmp}\') + Files[I].Name, ExpandConstant('{app}\models\') + Files[I].Name);
    end;
    DoneOfCurrent := DoneOfCurrent + Files[I].Bytes / 1000000;
  end;
end;

procedure DeleteTemporary;
var
  I: Integer;
begin
  for I := 0 to GetArrayLength(Files) - 1 do
    if (Files[I].Download = Current) and not Files[I].IsModel then
      DeleteFile(ExpandConstant('{tmp}\') + Files[I].Name);
end;

procedure ConvertDemucs;
var
  Code: Integer;
  Recipes: String;
begin
  ShowWork('Getting ' + Downloads[Current].Name + ' ready');
  Recipes := ExpandConstant('{app}\recipes\');
  if not ExecAndLogOutput(ExpandConstant('{app}\sinter_convert_demucs.exe'),
      ExpandConstant('--from "{tmp}" --to "{app}\models" "') + Recipes + 'htdemucs_ft.recipe" "' + Recipes + 'htdemucs_6s.recipe"',
      '', SW_HIDE, ewWaitUntilTerminated, Code, nil) then
    RaiseException(SysErrorMessage(Code));
  if Code <> 0 then
    RaiseException('The files could not be converted. Is the drive full?');
end;

procedure CopyFiles(Folder, Pattern: String);
var
  Item: TFindRec;
  Target: String;
begin
  if CompareText(RemoveBackslash(Folder), RemoveBackslash(ExpandConstant('{app}'))) = 0 then
    Exit;  // from an earlier setup
  if not FindFirst(AddBackslash(Folder) + Pattern, Item) then
    RaiseException('Could not find ' + Pattern + ' in ' + Folder);
  try
    repeat
      Target := ExpandConstant('{app}\') + Item.Name;
      if not CopyFile(AddBackslash(Folder) + Item.Name, Target, False) then
        RaiseException('Could not write ' + Target + '. Is the drive full, or Sinter open?');
    until not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

// NVIDIA's files go beside Sinter, from the PC or from the archive that was just downloaded.
procedure PutNvidiaFiles;
var
  Folder, Unpacked, Name, Oldest: String;
begin
  if Current = CudnnFiles then begin
    Folder := CudnnFolder;
    Name := 'cudnn';
    Oldest := CudnnOldest;
  end else begin
    Folder := CublasFolder;
    Name := 'cublas';
    Oldest := CublasOldest;
  end;
  ShowWork('Getting ' + Downloads[Current].Name + ' ready');
  Unpacked := ExpandConstant('{tmp}\') + Name;
  if Folder = '' then begin
    ExtractArchive(Unpacked + '.zip', Unpacked, '', True, nil);
    if Current = CudnnFiles then
      Folder := FolderWith(Unpacked, 'cudnn64_9.dll', Oldest, 5)
    else
      Folder := FolderWith(Unpacked, 'cublas64_13.dll', Oldest, 5);
    if Folder = '' then
      RaiseException('NVIDIA''s archive does not have the expected files.');
  end;
  CopyFiles(Folder, Name + '*.dll');
  DelTree(Unpacked, True, True, True);
end;

procedure GetCurrent;
begin
  if Wanted(Current) then
    GetFiles;
  if Current = Instruments then begin
    if Wanted(Current) then
      ConvertDemucs;
  end else if Downloads[Current].IsNvidia and UsesNvidia then
    PutNvidiaFiles;
  DeleteTemporary;
end;

// Without these beside it, Sinter uses the processor.
procedure DropNvidiaFiles;
begin
  DelTree(ExpandConstant('{app}\cudnn*64_9.dll'), False, True, False);
  DeleteFile(ExpandConstant('{app}\cublas64_13.dll'));
  DeleteFile(ExpandConstant('{app}\cublasLt64_13.dll'));
end;

// False if it was stopped, or something could not be had.
function GetEverything: Boolean;
var
  Tries: Integer;
  Error: String;
begin
  Result := False;
  StopPressed := False;
  Total := TotalMegabytes;
  DoneBefore := 0;
  if not UsesNvidia then
    DropNvidiaFiles;
  DownloadPage.SetProgress(0, 1000);
  DownloadPage.Show;
  try
    for Current := 0 to GetArrayLength(Downloads) - 1 do begin
      Tries := 0;
      repeat
        Tries := Tries + 1;
        Error := '';
        DoneOfCurrent := 0;
        try
          GetCurrent;
        except
          Error := GetExceptionMessage;
          Log(Downloads[Current].Name + ', try ' + IntToStr(Tries) + ': ' + Error);
        end;
        if StopPressed then
          Exit;
        // One short break in the connection is not worth a question.
        if (Error <> '') and (Tries > 1) then
          if SuppressibleMsgBox('Could not get ' + Downloads[Current].Name + '.' + #13#10#13#10 + Error, mbError, MB_RETRYCANCEL, IDCANCEL) <> IDRETRY then
            Exit;
      until Error = '';
      if Wanted(Current) then
        DoneBefore := DoneBefore + Megabytes(Current);
    end;
    Result := True;
  finally
    DownloadPage.Hide;
  end;
end;
