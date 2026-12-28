// The wizard's own pages: folder, graphics card, models and the download.
const
  CudnnTerms = 'https://docs.nvidia.com/cudnn/reference/eula';
  CudaTerms = 'https://docs.nvidia.com/cuda/eula/index.html';
  CudnnByHand = 'https://developer.nvidia.com/cudnn-downloads';
  CudaByHand = 'https://developer.nvidia.com/cuda-downloads';

var
  FolderPage: TInputDirWizardPage;
  CardPage, ModelsPage: TWizardPage;
  UseCard, UseProcessor: TNewRadioButton;
  AcceptNvidia, WithSections: TNewCheckBox;
  TotalLabel, CudnnState, CublasState: TNewStaticText;
  TermsLink, ByHandLink: TNewLinkLabel;
  CheckAgain: TNewButton;
  DownloadPage: TOutputProgressWizardPage;
  StopButton: TNewButton;
  HasNvidia, StopPressed: Boolean;

function AddText(Page: TWizardPage; Text: String; Left, Top, Width: Integer; Bold: Boolean): TNewStaticText;
begin
  Result := TNewStaticText.Create(Page);
  Result.Parent := Page.Surface;
  Result.AutoSize := False;
  Result.WordWrap := True;
  Result.Left := Left;
  Result.Top := Top;
  Result.Width := Width;
  Result.Caption := Text;
  if Bold then
    Result.Font.Style := [fsBold];
  Result.AdjustHeight;
end;

// ---- graphics card

function FindCard: String;
var
  Locator, Service, Cards: Variant;
  I: Integer;
  Name: String;
begin
  Result := '';
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Cards := Service.ExecQuery('SELECT Name FROM Win32_VideoController');
    for I := 0 to Cards.Count - 1 do begin
      Name := Cards.ItemIndex(I).Name;
      if Pos('NVIDIA', Uppercase(Name)) > 0 then begin
        HasNvidia := True;
        Result := Name;
      end else if Result = '' then
        Result := Name;
    end;
  except
    Log('Could not read the graphics card: ' + GetExceptionMessage);
  end;
end;

function UsesNvidia: Boolean;
begin
  Result := UseCard.Checked;
end;


procedure OpenPage(Sender: TObject; const Link: String; LinkType: TSysLinkType);
var
  Code: Integer;
begin
  if LinkType = sltURL then
    ShellExec('open', Link, '', '', SW_SHOWNORMAL, ewNoWait, Code);
end;

function NvidiaMegabytes: Double;
var
  I: Integer;
begin
  Result := 0;
  for I := 0 to GetArrayLength(Downloads) - 1 do
    if Downloads[I].IsNvidia and not Downloads[I].OnThisPc then
      Result := Result + Downloads[I].Megabytes;
end;

procedure CardChanged(Sender: TObject);
var
  Missing: Boolean;
begin
  Missing := NvidiaMegabytes > 0;
  AcceptNvidia.Visible := Missing;
  TermsLink.Visible := Missing;
  ByHandLink.Visible := Missing;
  CheckAgain.Visible := Missing;
  AcceptNvidia.Enabled := UsesNvidia;
  if WizardForm.CurPageID = CardPage.ID then
    WizardForm.NextButton.Enabled := (not UsesNvidia) or (not Missing) or AcceptNvidia.Checked;
end;

function StateText(I: Integer): String;
begin
  if Downloads[I].OnThisPc then
    Result := 'already on this PC'
  else
    Result := 'not found, ' + SizeText(Downloads[I].Megabytes) + ' to download';
end;

procedure CheckNvidia(Sender: TObject);
begin
  LookForNvidiaFiles;
  CudnnState.Caption := 'cuDNN: ' + StateText(CudnnFiles);
  CublasState.Caption := 'cuBLAS, part of CUDA 13: ' + StateText(CublasFiles);
  CardChanged(nil);
end;

function AddRadio(Text: String; Top: Integer): TNewRadioButton;
begin
  Result := TNewRadioButton.Create(CardPage);
  Result.Parent := CardPage.Surface;
  Result.Top := Top;
  Result.Width := CardPage.SurfaceWidth;
  Result.Height := ScaleY(20);
  Result.Caption := Text;
end;

function AddLinks(Text: String; Left, Top: Integer): TNewLinkLabel;
begin
  Result := TNewLinkLabel.Create(CardPage);
  Result.Parent := CardPage.Surface;
  Result.Left := Left;
  Result.Top := Top;
  Result.Caption := Text;
  Result.OnLinkClick := @OpenPage;
end;

procedure MakeCardPage(After: Integer);
var
  Card, Found: String;
  Y, Indent, TextWidth: Integer;
begin
  CardPage := CreateCustomPage(After, 'Graphics card', 'What should Sinter split songs with?');
  Card := FindCard;
  if HasNvidia then
    Found := 'Found: ' + Card
  else if Card <> '' then
    Found := 'Found: ' + Card + '. Only NVIDIA cards can speed Sinter up.'
  else
    Found := 'No graphics card was found.';
  Indent := ScaleX(22);
  TextWidth := CardPage.SurfaceWidth - Indent;
  Y := AddText(CardPage, Found, 0, 0, CardPage.SurfaceWidth, True).Height + ScaleY(14);

  UseProcessor := AddRadio('The processor (works on any PC, but splitting is much slower)', Y);
  UseProcessor.Checked := not HasNvidia;
  Y := Y + UseProcessor.Height + ScaleY(8);
  UseCard := AddRadio('The NVIDIA card (fast, needs two sets of files from NVIDIA)', Y);
  UseCard.Enabled := HasNvidia;
  UseCard.Checked := HasNvidia;
  Y := Y + UseCard.Height + ScaleY(4);

  CudnnState := AddText(CardPage, ' ', Indent, Y, TextWidth, False);
  Y := Y + CudnnState.Height + ScaleY(4);
  CublasState := AddText(CardPage, ' ', Indent, Y, TextWidth, False);
  Y := Y + CublasState.Height + ScaleY(14);

  AcceptNvidia := TNewCheckBox.Create(CardPage);
  AcceptNvidia.Parent := CardPage.Surface;
  AcceptNvidia.Left := Indent;
  AcceptNvidia.Top := Y;
  AcceptNvidia.Width := TextWidth;
  AcceptNvidia.Height := ScaleY(20);
  AcceptNvidia.Caption := 'Download what is missing from NVIDIA. I accept its terms';
  Y := Y + AcceptNvidia.Height + ScaleY(4);
  TermsLink := AddLinks('Terms: <a href="' + CudnnTerms + '">cuDNN</a> and <a href="' + CudaTerms + '">CUDA</a>', Indent, Y);
  Y := Y + TermsLink.Height + ScaleY(14);

  ByHandLink := AddLinks('Or get them yourself: <a href="' + CudnnByHand + '">cuDNN</a> and <a href="' + CudaByHand + '">CUDA Toolkit</a>', Indent, Y);
  CheckAgain := TNewButton.Create(CardPage);
  CheckAgain.Parent := CardPage.Surface;
  CheckAgain.Caption := 'Check again';
  CheckAgain.Width := ScaleX(100);
  CheckAgain.Height := WizardForm.NextButton.Height;
  CheckAgain.Left := CardPage.SurfaceWidth - CheckAgain.Width;
  CheckAgain.Top := Y - ScaleY(4);

  UseCard.OnClick := @CardChanged;
  UseProcessor.OnClick := @CardChanged;
  AcceptNvidia.OnClick := @CardChanged;
  CheckAgain.OnClick := @CheckNvidia;
  CheckNvidia(nil);
end;

// ---- models

function Wanted(I: Integer): Boolean;
begin
  if Downloads[I].IsNvidia then
    Result := UsesNvidia and not Downloads[I].OnThisPc
  else if Downloads[I].IsOptional then
    Result := WithSections.Checked
  else
    Result := True;
end;

function TotalMegabytes: Double;
var
  I: Integer;
begin
  Result := 0;
  for I := 0 to GetArrayLength(Downloads) - 1 do
    if Wanted(I) then
      Result := Result + Downloads[I].Megabytes;
end;

procedure ShowTotal(Sender: TObject);
begin
  if UsesNvidia and (NvidiaMegabytes > 0) then
    TotalLabel.Caption := 'Total with NVIDIA''s files: ' + SizeText(TotalMegabytes)
  else
    TotalLabel.Caption := 'Total: ' + SizeText(TotalMegabytes);
end;

procedure MakeModelsPage(After: Integer);
var
  I, Y, Indent, SizeWidth: Integer;
  Size: TNewStaticText;
begin
  ModelsPage := CreateCustomPage(After, 'Models', 'These listen to your songs. They are other people''s work, each with its own licence.');
  Indent := ScaleX(22);
  SizeWidth := ScaleX(80);
  Y := 0;
  for I := 0 to GetArrayLength(Downloads) - 1 do begin
    if Downloads[I].IsNvidia then
      Continue;
    if Downloads[I].IsOptional then begin
      WithSections := TNewCheckBox.Create(ModelsPage);
      WithSections.Parent := ModelsPage.Surface;
      WithSections.Left := ScaleX(6);
      WithSections.Top := Y - ScaleY(2);
      WithSections.Width := ModelsPage.SurfaceWidth - SizeWidth - WithSections.Left;
      WithSections.Height := ScaleY(20);
      WithSections.Caption := Downloads[I].Name + ' (optional): ' + Downloads[I].Purpose;
      WithSections.Font.Style := [fsBold];
      WithSections.Checked := True;
      WithSections.OnClick := @ShowTotal;
    end else
      AddText(ModelsPage, Downloads[I].Name + ': ' + Downloads[I].Purpose, Indent, Y, ModelsPage.SurfaceWidth - Indent - SizeWidth, True);
    Size := AddText(ModelsPage, SizeText(Downloads[I].Megabytes), ModelsPage.SurfaceWidth - SizeWidth, Y, SizeWidth, False);
    Size.Alignment := taRightJustify;
    AddText(ModelsPage, Downloads[I].Credit, Indent, Y + ScaleY(18), ModelsPage.SurfaceWidth - Indent, False);
    Y := Y + ScaleY(44);
  end;
  TotalLabel := AddText(ModelsPage, ' ', Indent, Y + ScaleY(4), ModelsPage.SurfaceWidth - Indent, True);
end;

// ---- download (pretend, in the preview)

procedure StopClicked(Sender: TObject);
begin
  StopPressed := MsgBox('Stop the download? You can start it again from here.', mbConfirmation, MB_YESNO) = IDYES;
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

function PretendDownload: Boolean;
var
  I, Step: Integer;
  Before, Here, Total: Double;
begin
  StopPressed := False;
  Before := 0;
  Total := TotalMegabytes;
  DownloadPage.SetProgress(0, 1000);
  DownloadPage.Show;
  try
    for I := 0 to GetArrayLength(Downloads) - 1 do begin
      if not Wanted(I) then
        Continue;
      for Step := 1 to 40 do begin
        Here := Downloads[I].Megabytes * Step / 40;
        DownloadPage.SetText(Downloads[I].Name + ': ' + SizeText(Here) + ' of ' + SizeText(Downloads[I].Megabytes),
          'Total: ' + SizeText(Before + Here) + ' of ' + SizeText(Total));
        DownloadPage.SetProgress(Round((Before + Here) / Total * 1000), 1000);
        if StopPressed then
          Break;
        Sleep(50);
      end;
      if StopPressed then
        Break;
      Before := Before + Downloads[I].Megabytes;
    end;
  finally
    DownloadPage.Hide;
  end;
  Result := not StopPressed;
end;

// ---- wizard events

procedure InitializeWizard;
begin
  FillDownloads;
  FolderPage := CreateInputDirPage(wpLicense, 'Folder', 'Where should Sinter go?',
    'Setup puts Sinter and its models in this folder. Pick a drive with 8 GB free.', False, '');
  FolderPage.Add('');
  FolderPage.Values[0] := ExpandConstant('{localappdata}\Programs\Sinter');
  MakeCardPage(FolderPage.ID);
  MakeModelsPage(CardPage.ID);
  MakeDownloadPage;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = CardPage.ID then
    CardChanged(nil)
  else if CurPageID = ModelsPage.ID then
    ShowTotal(nil);
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  I: Integer;
begin
  Result := 'Folder:' + NewLine + Space + FolderPage.Values[0] + NewLine + NewLine + 'Download, ' + SizeText(TotalMegabytes) + ':' + NewLine;
  for I := 0 to GetArrayLength(Downloads) - 1 do
    if Wanted(I) then
      Result := Result + Space + Downloads[I].Name + ': ' + SizeText(Downloads[I].Megabytes) + NewLine;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = wpReady then
    Result := PretendDownload;
end;
