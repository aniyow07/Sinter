"""Write the recipes that let the setup wizard make the Demucs networks without Python.

    uv run --project tools tools/export/make_demucs_recipe.py [--model htdemucs_ft]

Needs the exported networks (export_htdemucs.py) and Meta's original files, which that script
downloads. Writes models/<model>.recipe, for sinter_convert_demucs (src/convert).

A recipe holds the bytes of the ONNX file that are not weights, and for each weight where it is in
the original file and how it is turned. It holds no weights: the script stops if it finds a weight
it cannot trace back to the original.

Layout, little-endian: "SNTRCP01"; u32 count, then the networks (original's name, u64 size, SHA-256,
output's name, SHA-256; a name is u16 length + UTF-8); u32 count, then the pieces:
  u8 0, u64 length, bytes                                               copied as they are
  u8 1, u64 byte offset, f32 scale, u8 rank, u32 dims, u32 strides      16-bit floats, see recipe.h
"""

from __future__ import annotations

import argparse
import hashlib
import itertools
import struct
import sys
import zipfile
from pathlib import Path

import numpy as np
import onnx
import torch
from onnx import numpy_helper

REPO = Path(__file__).resolve().parents[2]
# Meta's file for each network, as named on its server.
ORIGINALS = {
    "htdemucs_ft": {"htdemucs_ft_drums": "f7e0c4bc-ba3fe64a.th", "htdemucs_ft_bass": "d12395a8-e57c48e6.th",
                    "htdemucs_ft_other": "92cfc3b6-ef3bcb9c.th", "htdemucs_ft_vocals": "04573f0d-f3cf25b2.th"},
    "htdemucs_6s": {"htdemucs_6s": "5c90dfd2-34c22ccb.th"},
}
FREQ_EMB = "freq_emb.embedding.weight"
FREQ_EMB_SCALE = 10.0  # ScaledEmbedding multiplies its weight by this; the export folds it in


def digest(array: np.ndarray) -> bytes:
    return hashlib.sha1(np.ascontiguousarray(array).tobytes()).digest()


def storage_offsets(path: Path) -> dict[bytes, int]:
    """SHA-1 of each stored tensor -> where its bytes start in the (uncompressed) zip."""
    offsets = {}
    with zipfile.ZipFile(path) as archive, open(path, "rb") as raw:
        for info in archive.infolist():
            assert info.compress_type == zipfile.ZIP_STORED
            raw.seek(info.header_offset + 26)
            name_length, extra_length = struct.unpack("<HH", raw.read(4))
            start = info.header_offset + 30 + name_length + extra_length
            offsets.setdefault(hashlib.sha1(archive.read(info)).digest(), start)
    return offsets


def weight_index(path: Path) -> dict[bytes, tuple]:
    """SHA-1 of a weight as the ONNX file may hold it -> (offset, scale, dims, strides)."""
    state = torch.load(path, map_location="cpu", weights_only=False)["state"]
    offsets = storage_offsets(path)
    index = {}
    for name, tensor in state.items():
        half = tensor.contiguous().numpy()
        assert half.dtype == np.float16, name
        start = offsets[hashlib.sha1(half.tobytes()).digest()]
        views = [(0, half)]
        if ".in_proj_" in name:  # query, key and value in one; the export splits them
            n = half.shape[0] // 3
            views += [(a, half[a:b]) for a, b in ((0, n), (n, 2 * n), (2 * n, 3 * n), (n, 3 * n))]
        scale = FREQ_EMB_SCALE if name == FREQ_EMB else 1.0
        for row, view in views:
            offset = start + row * half.strides[0]
            for order in itertools.permutations(range(view.ndim)):
                turned = view.transpose(order)
                key = digest(turned.astype(np.float32) * np.float32(scale))
                if order == tuple(range(view.ndim)):  # also any reshape: one straight run
                    index.setdefault(key, (offset, scale, (view.size,), (1,)))
                else:
                    index.setdefault(key, (offset, scale, turned.shape, tuple(s // 2 for s in turned.strides)))
    return index


def pieces_of(onnx_path: Path, original: Path) -> list:
    index = weight_index(original)
    data = onnx_path.read_bytes()
    pieces, at = [], 0
    for tensor in onnx.load_from_string(data).graph.initializer:
        values = numpy_helper.to_array(tensor)
        if values.dtype != np.float32:
            continue  # shapes and indices
        weight = index.get(digest(values))
        if weight is None:
            raise SystemExit(f"{onnx_path.name}: {tensor.name} {values.shape} is not in {original.name}")
        start = data.index(tensor.raw_data, at)
        pieces += [data[at:start], weight]
        at = start + len(tensor.raw_data)
    pieces.append(data[at:])
    return pieces


def name_bytes(name: str) -> bytes:
    return struct.pack("<H", len(name.encode())) + name.encode()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", choices=ORIGINALS, default="htdemucs_ft")
    parser.add_argument("--models", type=Path, default=REPO / "models")
    parser.add_argument("--originals", type=Path, default=Path(torch.hub.get_dir()) / "checkpoints")
    args = parser.parse_args()

    networks, shared = b"", None
    for network, original_name in ORIGINALS[args.model].items():
        original, exported = args.originals / original_name, args.models / f"{network}.onnx"
        pieces = pieces_of(exported, original)
        if shared is not None and pieces != shared:
            raise SystemExit(f"{network} is not built like the networks before it")
        shared = pieces
        source = original.read_bytes()
        networks += name_bytes(original.name) + struct.pack("<Q", len(source)) + hashlib.sha256(source).digest()
        networks += name_bytes(exported.name) + hashlib.sha256(exported.read_bytes()).digest()
        print(f"{network}: {len(pieces) // 2} weights traced to {original.name}")

    out = bytearray(b"SNTRCP01" + struct.pack("<I", len(ORIGINALS[args.model])) + networks)
    out += struct.pack("<I", len(shared))
    for piece in shared:
        if isinstance(piece, bytes):
            out += struct.pack("<BQ", 0, len(piece)) + piece
        else:
            offset, scale, dims, strides = piece
            out += struct.pack(f"<BQfB{len(dims)}I{len(strides)}I", 1, offset, scale, len(dims), *dims, *strides)
    path = args.models / f"{args.model}.recipe"
    path.write_bytes(out)
    print(f"wrote {path} ({len(out) / 1e6:.1f} MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
