// What the setup downloads, and which files that gives. Every file is checked against its SHA-256.
// Mirror is for trying the setup out: all files come from one address, by their names.
#ifndef Mirror
  #define Mirror ""
#endif
#ifndef CublasSha
  #define CublasSha "0974318e9861a61cb9091cf7de8d4c2880e9787fe311cb4bcbd08865663c5f43"
#endif
const
  Converted = '{#ModelsUrl}/';
  DemucsOriginals = 'https://dl.fbaipublicfiles.com/demucs/hybrid_transformer/';
  Drone = 'https://github.com/lvndry/drone/raw/2c2481ca37fae2bbded615d2cf881e3774ce95e5/weights/drone-v2.onnx';
  CudnnUrl = 'https://files.pythonhosted.org/packages/48/9c/26e6bdd31c97c389aa565b49c916be0dec17dd61dad6cd33fee286d1b946/nvidia_cudnn_cu13-9.28.1.4-py3-none-win_amd64.whl';
  CublasUrl = 'https://developer.download.nvidia.com/compute/cuda/redist/libcublas/windows-x86_64/libcublas-windows-x86_64-13.8.0.4-archive.zip';

type
  TDownload = record
    Name, Purpose, Credit: String;
    IsNvidia, IsOptional: Boolean;
    OnThisPc: Boolean;  // there already, so not downloaded
  end;
  // A file of a download. A model file goes to the models folder as it is; the others (Demucs'
  // originals, NVIDIA's archives) are only used to make the files that Sinter needs.
  TFile = record
    Download: Integer;
    Url, Name, Sha: String;
    Bytes: Double;
    IsModel: Boolean;
  end;
  TResult = record  // a file that has to be in the models folder in the end
    Download: Integer;
    Name: String;
    Bytes: Int64;
  end;

var
  Downloads: array of TDownload;
  Files: array of TFile;
  Results: array of TResult;
  Instruments, CudnnFiles, CublasFiles: Integer;  // their places in Downloads

procedure AddDownload(Name, Purpose, Credit: String; IsNvidia, IsOptional: Boolean);
var
  I: Integer;
begin
  I := GetArrayLength(Downloads);
  SetArrayLength(Downloads, I + 1);
  Downloads[I].Name := Name;
  Downloads[I].Purpose := Purpose;
  Downloads[I].Credit := Credit;
  Downloads[I].IsNvidia := IsNvidia;
  Downloads[I].IsOptional := IsOptional;
end;

// The next three belong to the download added last.
procedure AddFile(Url, Name, Sha: String; Bytes: Int64);
var
  I: Integer;
begin
  I := GetArrayLength(Files);
  SetArrayLength(Files, I + 1);
  Files[I].Download := GetArrayLength(Downloads) - 1;
  Files[I].Url := Url;
  if '{#Mirror}' <> '' then
    Files[I].Url := '{#Mirror}/' + Name;
  Files[I].Name := Name;
  Files[I].Sha := Sha;
  Files[I].Bytes := Bytes;
end;

procedure AddResult(Name: String; Bytes: Int64);
var
  I: Integer;
begin
  I := GetArrayLength(Results);
  SetArrayLength(Results, I + 1);
  Results[I].Download := GetArrayLength(Downloads) - 1;
  Results[I].Name := Name;
  Results[I].Bytes := Bytes;
end;

procedure AddModel(Url, Name, Sha: String; Bytes: Int64);
begin
  AddFile(Url, Name, Sha, Bytes);
  Files[GetArrayLength(Files) - 1].IsModel := True;
  AddResult(Name, Bytes);
end;

procedure AddConverted(Name, Sha: String; Bytes: Int64);
begin
  AddModel(Converted + Name, Name, Sha, Bytes);
end;

procedure AddOriginal(Name, Sha: String; Bytes: Int64);
begin
  AddFile(DemucsOriginals + Name, Name, Sha, Bytes);
end;

procedure FillDownloads;
begin
  AddDownload('Vocals', 'pulls out the singing', 'Mel-Band RoFormer by Kimberley Jensen. MIT', False, False);
  AddConverted('mel_band_roformer_kim.onnx', 'ba3a40938de4bceb89e55a8d6761880d97dbac23f4e7ed6957f5b2b2b683c9d4', 914036997);

  Instruments := GetArrayLength(Downloads);
  AddDownload('Instruments', 'drums, bass, other, and optional guitar and piano', 'Demucs by Meta. Code MIT, model licence not clear', False, False);
  AddOriginal('f7e0c4bc-ba3fe64a.th', 'ba3fe64ae8ef66ac9a4857222ce48efbdc5eb3ad375cb79dd13debee5aaa4066', 84141271);
  AddOriginal('d12395a8-e57c48e6.th', 'e57c48e6b0e38af4f7118d7bd08c49f0a0c0edf7d09143bdd902ea0d237303e6', 84141271);
  AddOriginal('92cfc3b6-ef3bcb9c.th', 'ef3bcb9c8b40d14ae5d51b6db2587339cc12c6b77c0be151ce6d69002e087bf2', 84141271);
  AddOriginal('04573f0d-f3cf25b2.th', 'f3cf25b222c4eed7cd49dd8b2c9597d50c18bd154090f7b919cfa5f93cf22c49', 84141271);
  AddOriginal('5c90dfd2-34c22ccb.th', '34c22ccb381c6f9fdbf324f04e1e2fe21aaaf293f5ded163a162697ff9a02ddd', 54996327);
  AddResult('htdemucs_ft_drums.onnx', 174264749);
  AddResult('htdemucs_ft_bass.onnx', 174264749);
  AddResult('htdemucs_ft_other.onnx', 174264749);
  AddResult('htdemucs_ft_vocals.onnx', 174264749);
  AddResult('htdemucs_6s.onnx', 114560331);

  AddDownload('Beats', 'finds the tempo and the bars', 'Beat This! by JKU Linz. MIT', False, False);
  AddConverted('beat_this_final0.onnx', '340030314e0f3223faf4e29a97b447cc8b13a149a0cb16165cebeb1620f2b304', 83106060);

  AddDownload('Key', 'finds the key, so songs fit together', 'drone by lvndry. MIT', False, False);
  AddModel(Drone, 'drone_v2.onnx', 'd0f0f1dff52150b8c3fe1b7d70958a6fe17cdb862ba921421fecefeb4d302d0f', 462056);

  AddDownload('Sections', 'marks the intro, verse and chorus', 'SongFormer, CC BY 4.0. MuQ, CC BY-NC 4.0. MusicFM, MIT', False, True);
  AddConverted('songformer_muq_mel.onnx', 'b1c124d75fabd590f126067aebb9c7ca67868b908b1592bfc44123c0bc036fe4', 17322469);
  AddConverted('songformer_muq_front.onnx', 'dd4090c3d588a254bd847368618a5460e1fd45bdb41926260ecd338039a80b50', 104916496);
  AddConverted('songformer_muq_encoder.onnx', 'ecb544b5e75ef2fcfa106924a87085f99c290dfbac6e1113a36a932219c89190', 967113091);
  AddConverted('songformer_musicfm_mel.onnx', '6a6a30f61bd4b3d86a497adf94aaf37ea3ce0f74087755708f237d71ad92bb05', 17322469);
  AddConverted('songformer_musicfm_front.onnx', '6e9b831079cbb41d32df67c21814eed5cfe81f5df2d7affc0e9917c53acd1733', 104916496);
  AddConverted('songformer_musicfm_encoder.onnx', 'e9acb5217aa207c280b52f9892899abc81de9cb4efe6b988aeda8303cd325176', 967113091);
  AddConverted('songformer_head.onnx', 'b83405dc76e32356f05437c8ea44c84a64c6c5b12988e43f48c2b5d06d749222', 104560873);

  CudnnFiles := GetArrayLength(Downloads);
  AddDownload('cuDNN from NVIDIA', 'runs the models on the graphics card', 'NVIDIA''s own terms', True, False);
  AddFile(CudnnUrl, 'cudnn.zip', '73d874c6bd8a1c75ca040228f77c4e163efe9bab3b65bd85914e2b7334ac68ee', 407065099);
  CublasFiles := GetArrayLength(Downloads);
  AddDownload('cuBLAS from NVIDIA', 'runs the models on the graphics card', 'NVIDIA''s own terms', True, False);
  AddFile(CublasUrl, 'cublas.zip', '{#CublasSha}', 422415931);
end;

function Megabytes(Download: Integer): Double;
var
  I: Integer;
begin
  Result := 0;
  for I := 0 to GetArrayLength(Files) - 1 do
    if Files[I].Download = Download then
      Result := Result + Files[I].Bytes / 1000000;
end;

// Files are put there only once they are checked, so the size is enough to know a finished one.
function ModelThere(Folder, Name: String; Bytes: Int64): Boolean;
var
  Size: Int64;
begin
  Result := FileSize64(AddBackslash(Folder) + 'models\' + Name, Size) and (Size = Bytes);
end;

procedure LookForModels(Folder: String);
var
  I: Integer;
begin
  for I := 0 to GetArrayLength(Downloads) - 1 do
    if not Downloads[I].IsNvidia then
      Downloads[I].OnThisPc := True;
  for I := 0 to GetArrayLength(Results) - 1 do
    if not ModelThere(Folder, Results[I].Name, Results[I].Bytes) then
      Downloads[Results[I].Download].OnThisPc := False;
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
