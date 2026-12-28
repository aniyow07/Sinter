# convert

Makes the app's Demucs networks from Meta's original files, without Python. The setup wizard runs it
on the user's PC, because the licence of the Demucs weights is not clear enough to share converted copies.

A **recipe** (made by `tools/export/make_demucs_recipe.py`) lists how to write each ONNX file: bytes
that are the same for everyone (the network's structure) and, for every weight, where it is in the
original file. A recipe holds no weights. The original is checked by SHA-256 before it is used and
the result before it is kept, so a converted file is byte for byte the one the Python export makes.

| File | What it does |
| --- | --- |
| `recipe.h/.cpp` | Reads a recipe (`loadRecipe`) and carries it out (`convertNetwork`). |
| `half_float.h` | 16-bit to 32-bit float: the originals are stored in 16 bits. |
| `sha256.h/.cpp` | SHA-256 through Windows' own library. |
| `convert_main.cpp` | The program `sinter_convert_demucs --from <originals> --to <models> <recipe>...`. |
