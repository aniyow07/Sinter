// Looks for NVIDIA's files on this PC, so that only the missing ones are downloaded.
// Sinter needs CUDA 13's cuBLAS and a cuDNN 9 made for CUDA 13, no older than the ones it is
// tested with (NVIDIA keeps newer ones of the same major version compatible).
const
  CudnnOldest = '9.28.1.4';
  CublasOldest = '6.14.11.1380';  // the file version of cuBLAS 13.8

var
  CudnnFolder, CublasFolder: String;  // where they were found, or empty

// The folder under Folder that has FileName, of at least version Oldest. Empty: none.
function FolderWith(Folder, FileName, Oldest: String; Depth: Integer): String;
var
  Item: TFindRec;
  Found, Needed: Int64;
begin
  Result := '';
  if GetPackedVersion(AddBackslash(Folder) + FileName, Found) and StrToVersion(Oldest, Needed) and
     (ComparePackedVersion(Found, Needed) >= 0) then begin
    Result := Folder;
    Exit;
  end;
  if (Depth = 0) or not FindFirst(AddBackslash(Folder) + '*', Item) then
    Exit;
  try
    repeat
      if (Item.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0) and (Item.Name <> '.') and (Item.Name <> '..') and
         (CompareText(Item.Name, 'arm64') <> 0) then  // the same files for another processor
        Result := FolderWith(AddBackslash(Folder) + Item.Name, FileName, Oldest, Depth - 1);
    until (Result <> '') or not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

// The same in any folder of Parent that matches Pattern, below its folder Below.
function FolderIn(Parent, Pattern, Below, FileName, Oldest: String): String;
var
  Item: TFindRec;
begin
  Result := '';
  if not FindFirst(AddBackslash(Parent) + Pattern, Item) then
    Exit;
  try
    repeat
      if Item.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0 then
        Result := FolderWith(RemoveBackslash(AddBackslash(Parent) + AddBackslash(Item.Name) + Below), FileName, Oldest, 2);
    until (Result <> '') or not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

function FindCublas: String;
begin
  Result := FolderIn(ExpandConstant('{param:cuda|{commonpf64}\NVIDIA GPU Computing Toolkit\CUDA}'), 'v13.*', 'bin', 'cublas64_13.dll', CublasOldest);
  if not FileExists(AddBackslash(Result) + 'cublasLt64_13.dll') then
    Result := '';
end;

// NVIDIA's cuDNN installer makes CUDNN\v9.x\bin\<CUDA version>.
function FindCudnn: String;
var
  Root: String;
  Item: TFindRec;
begin
  Result := '';
  Root := AddBackslash(ExpandConstant('{param:cudnn|{commonpf64}\NVIDIA\CUDNN}'));
  if not FindFirst(Root + 'v9.*', Item) then
    Exit;
  try
    repeat
      Result := FolderIn(Root + AddBackslash(Item.Name) + 'bin', '13*', '', 'cudnn64_9.dll', CudnnOldest);
    until (Result <> '') or not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

// An earlier setup may have put them beside Sinter already.
procedure LookForNvidiaFiles;
begin
  CudnnFolder := FolderWith(WizardDirValue, 'cudnn64_9.dll', CudnnOldest, 0);
  if CudnnFolder = '' then
    CudnnFolder := FindCudnn;
  CublasFolder := FolderWith(WizardDirValue, 'cublas64_13.dll', CublasOldest, 0);
  if not FileExists(AddBackslash(CublasFolder) + 'cublasLt64_13.dll') then
    CublasFolder := '';
  if CublasFolder = '' then
    CublasFolder := FindCublas;
  Downloads[CudnnFiles].OnThisPc := CudnnFolder <> '';
  Downloads[CublasFiles].OnThisPc := CublasFolder <> '';
end;
