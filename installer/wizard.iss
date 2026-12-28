// What happens when: Inno Setup calls these.
var
  Complete: Boolean;

procedure InitializeWizard;
begin
  FillDownloads;
  MakeCardPage(wpSelectDir);
  MakeModelsPage(CardPage.ID);
  MakeDownloadPage;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = CardPage.ID then
    CheckNvidia(nil)  // the folder is known now
  else if CurPageID = ModelsPage.ID then begin
    LookForModels(WizardDirValue);
    ShowTotal(nil);
  end else if (CurPageID = wpFinished) and not Complete then begin
    WizardForm.FinishedHeadingLabel.Caption := 'Sinter still needs files';
    WizardForm.FinishedLabel.Caption := 'Sinter is installed, but not everything was downloaded. Run this setup again to get the rest: what is done is kept.';
    WizardForm.RunList.Checked[0] := False;  // it can't add songs yet
  end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  I: Integer;
begin
  Result := 'Folder:' + NewLine + Space + WizardDirValue + NewLine + NewLine;
  if TotalMegabytes = 0 then begin
    Result := Result + 'Nothing to download';
    Exit;
  end;
  Result := Result + 'Download, ' + SizeText(TotalMegabytes) + ':' + NewLine;
  for I := 0 to GetArrayLength(Downloads) - 1 do
    if Wanted(I) then
      Result := Result + Space + Downloads[I].Name + ': ' + SizeText(Megabytes(I)) + NewLine;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    Complete := GetEverything;
end;
