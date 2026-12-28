// Looks for NVIDIA's files on this PC, so that only the missing ones are downloaded.
// Sinter needs CUDA 13's cuBLAS and a cuDNN 9 made for CUDA 13.

function HasFileUnder(Folder, FileName: String; Depth: Integer): Boolean;
var
  Item: TFindRec;
begin
  Result := FileExists(AddBackslash(Folder) + FileName);
  if Result or (Depth = 0) or not FindFirst(AddBackslash(Folder) + '*', Item) then
    Exit;
  try
    repeat
      if (Item.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0) and (Item.Name <> '.') and (Item.Name <> '..') then
        Result := HasFileUnder(AddBackslash(Folder) + Item.Name, FileName, Depth - 1);
    until Result or not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

// Any folder in Parent that matches Pattern and has FileName somewhere below Below.
function HasFileIn(Parent, Pattern, Below, FileName: String): Boolean;
var
  Item: TFindRec;
begin
  Result := False;
  if not FindFirst(AddBackslash(Parent) + Pattern, Item) then
    Exit;
  try
    repeat
      if Item.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0 then
        Result := HasFileUnder(AddBackslash(Parent) + AddBackslash(Item.Name) + Below, FileName, 2);
    until Result or not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

function CublasOnThisPc: Boolean;
var
  Toolkits: String;
begin
  Toolkits := ExpandConstant('{param:cuda|{commonpf64}\NVIDIA GPU Computing Toolkit\CUDA}');
  Result := HasFileIn(Toolkits, 'v13.*', 'bin', 'cublas64_13.dll') and HasFileIn(Toolkits, 'v13.*', 'bin', 'cublasLt64_13.dll');
end;

// NVIDIA's cuDNN installer makes CUDNN\v9.x\bin\<CUDA version>.
function CudnnOnThisPc: Boolean;
var
  Root: String;
  Item: TFindRec;
begin
  Result := False;
  Root := AddBackslash(ExpandConstant('{param:cudnn|{commonpf64}\NVIDIA\CUDNN}'));
  if not FindFirst(Root + 'v9.*', Item) then
    Exit;
  try
    repeat
      Result := HasFileIn(Root + AddBackslash(Item.Name) + 'bin', '13*', '', 'cudnn64_9.dll');
    until Result or not FindNext(Item);
  finally
    FindClose(Item);
  end;
end;

procedure LookForNvidiaFiles;
begin
  Downloads[CudnnFiles].OnThisPc := CudnnOnThisPc;
  Downloads[CublasFiles].OnThisPc := CublasOnThisPc;
end;
