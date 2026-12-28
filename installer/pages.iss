// The wizard's own pages: the graphics card and the models.
const
  CudnnTerms = 'https://docs.nvidia.com/cudnn/reference/eula';
  CudaTerms = 'https://docs.nvidia.com/cuda/eula/index.html';
  CudnnByHand = 'https://developer.nvidia.com/cudnn-downloads';
  CudaByHand = 'https://developer.nvidia.com/cuda-downloads';

var
  CardPage, ModelsPage: TWizardPage;
  UseCard, UseProcessor: TNewRadioButton;
  AcceptNvidia, WithSections: TNewCheckBox;
  TotalLabel, CudnnState, CublasState: TNewStaticText;
  SizeLabels: array of TNewStaticText;  // one for each of Downloads
  TermsLink, ByHandLink: TNewLinkLabel;
  CheckAgain: TNewButton;
  HasNvidia, CardTooOld, DriverTooOld: Boolean;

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

// CUDA 13 needs a Turing card (RTX, GTX 16) or a later one, and driver 580 or later.
const
  FirstTuring = $1E00;  // PCI device numbers grow with the generations
  OldestDriver = 580;

// "PCI\VEN_10DE&DEV_2D98&..." -> $2D98
function DeviceNumber(PnpId: String): Integer;
var
  At: Integer;
begin
  At := Pos('DEV_', Uppercase(PnpId));
  Result := 0;
  if At > 0 then
    Result := StrToIntDef('$' + Copy(PnpId, At + 4, 4), 0);
end;

// Windows' "32.0.16.2147" is NVIDIA's 621.47: the last five digits.
function DriverNumber(Version: String): Integer;
begin
  StringChangeEx(Version, '.', '', True);
  Result := StrToIntDef(Copy(Version, Length(Version) - 4, 3), 0);
end;

function FindCard: String;
var
  Locator, Service, Cards, Card: Variant;
  I, Device, Driver: Integer;
  Name: String;
begin
  Result := '';
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Cards := Service.ExecQuery('SELECT Name, PNPDeviceID, DriverVersion FROM Win32_VideoController');
    for I := 0 to Cards.Count - 1 do begin
      Card := Cards.ItemIndex(I);
      Name := Card.Name;
      if Pos('NVIDIA', Uppercase(Name)) > 0 then begin
        HasNvidia := True;
        Result := Name;
        Device := DeviceNumber(Card.PNPDeviceID);
        Driver := DriverNumber(Card.DriverVersion);
        Log(Format('%s: device %x, driver %d', [Name, Device, Driver]));
        // A number that could not be read counts as fine.
        CardTooOld := (Device > 0) and (Device < FirstTuring);
        DriverTooOld := (Driver > 0) and (Driver < OldestDriver);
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
      Result := Result + Megabytes(I);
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
    Result := 'not found, ' + SizeText(Megabytes(I)) + ' to download';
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
  if HasNvidia and CardTooOld then
    Found := 'Found: ' + Card + '. It is too old for this: Sinter needs an RTX, a GTX 16 or a newer card.'
  else if HasNvidia and DriverTooOld then
    Found := 'Found: ' + Card + '. Its driver is too old: update it to 580 or newer, or Sinter will use the processor.'
  else if HasNvidia then
    Found := 'Found: ' + Card
  else if Card <> '' then
    Found := 'Found: ' + Card + '. Only NVIDIA cards can speed Sinter up.'
  else
    Found := 'No graphics card was found.';
  Indent := ScaleX(22);
  TextWidth := CardPage.SurfaceWidth - Indent;
  Y := AddText(CardPage, Found, 0, 0, CardPage.SurfaceWidth, True).Height + ScaleY(14);

  UseProcessor := AddRadio('The processor (works on any PC, but one song can take an hour)', Y);
  UseProcessor.Checked := not HasNvidia or CardTooOld;
  Y := Y + UseProcessor.Height + ScaleY(8);
  UseCard := AddRadio('The NVIDIA card (fast, needs two sets of files from NVIDIA)', Y);
  UseCard.Enabled := HasNvidia and not CardTooOld;
  UseCard.Checked := UseCard.Enabled;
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
  if Downloads[I].OnThisPc then
    Result := False
  else if Downloads[I].IsNvidia then
    Result := UsesNvidia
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
      Result := Result + Megabytes(I);
end;

procedure ShowTotal(Sender: TObject);
var
  I: Integer;
begin
  for I := 0 to GetArrayLength(Downloads) - 1 do
    if not Downloads[I].IsNvidia then
      if Downloads[I].OnThisPc then
        SizeLabels[I].Caption := 'already here'
      else
        SizeLabels[I].Caption := SizeText(Megabytes(I));
  if TotalMegabytes = 0 then
    TotalLabel.Caption := 'Nothing to download'
  else if UsesNvidia and (NvidiaMegabytes > 0) then
    TotalLabel.Caption := 'Total with NVIDIA''s files: ' + SizeText(TotalMegabytes)
  else
    TotalLabel.Caption := 'Total: ' + SizeText(TotalMegabytes);
end;

procedure MakeModelsPage(After: Integer);
var
  I, Y, Indent, SizeWidth: Integer;
begin
  ModelsPage := CreateCustomPage(After, 'Models', 'These listen to your songs. They are other people''s work, each with its own licence.');
  Indent := ScaleX(22);
  SizeWidth := ScaleX(80);
  SetArrayLength(SizeLabels, GetArrayLength(Downloads));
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
    SizeLabels[I] := AddText(ModelsPage, ' ', ModelsPage.SurfaceWidth - SizeWidth, Y, SizeWidth, False);
    SizeLabels[I].Alignment := taRightJustify;
    AddText(ModelsPage, Downloads[I].Credit, Indent, Y + ScaleY(18), ModelsPage.SurfaceWidth - Indent, False);
    Y := Y + ScaleY(44);
  end;
  TotalLabel := AddText(ModelsPage, ' ', Indent, Y + ScaleY(4), ModelsPage.SurfaceWidth - Indent, True);
end;
