// What the setup downloads. Sizes are in megabytes (1,000,000 bytes) and are the download's.
type
  TDownload = record
    Name, Purpose, Credit: String;
    Megabytes: Double;
    IsNvidia, IsOptional: Boolean;
    OnThisPc: Boolean;  // found already, so not downloaded
  end;

var
  Downloads: array of TDownload;
  CudnnFiles, CublasFiles: Integer;  // their places in Downloads

procedure AddDownload(Name, Purpose, Credit: String; Megabytes: Double; IsNvidia, IsOptional: Boolean);
var
  I: Integer;
begin
  I := GetArrayLength(Downloads);
  SetArrayLength(Downloads, I + 1);
  Downloads[I].Name := Name;
  Downloads[I].Purpose := Purpose;
  Downloads[I].Credit := Credit;
  Downloads[I].Megabytes := Megabytes;
  Downloads[I].IsNvidia := IsNvidia;
  Downloads[I].IsOptional := IsOptional;
end;

procedure FillDownloads;
begin
  AddDownload('Vocals', 'pulls out the singing', 'Mel-Band RoFormer by Kimberley Jensen. MIT', 914, False, False);
  AddDownload('Instruments', 'drums, bass, other, and optional guitar and piano', 'Demucs by Meta. Code MIT, model licence not clear', 392, False, False);
  AddDownload('Beats', 'finds the tempo and the bars', 'Beat This! by JKU Linz. MIT', 83, False, False);
  AddDownload('Key', 'finds the key, so songs fit together', 'drone by lvndry. MIT', 0.5, False, False);
  AddDownload('Sections', 'marks the intro, verse and chorus', 'SongFormer, CC BY 4.0. MuQ, CC BY-NC 4.0. MusicFM, MIT', 2283, False, True);
  CudnnFiles := GetArrayLength(Downloads);
  AddDownload('cuDNN from NVIDIA', 'runs the models on the graphics card', 'NVIDIA''s own terms', 407, True, False);
  CublasFiles := GetArrayLength(Downloads);
  AddDownload('cuBLAS from NVIDIA', 'runs the models on the graphics card', 'NVIDIA''s own terms', 422, True, False);
end;

function SizeText(Megabytes: Double): String;
begin
  if Megabytes >= 1000 then
    Result := Format('%.1f GB', [Megabytes / 1000])
  else if Megabytes < 1 then
    Result := 'under 1 MB'
  else
    Result := Format('%.0f MB', [Megabytes]);
end;
