#pragma once

// How to make ONNX networks from original PyTorch files without PyTorch.
// Written by tools/export/make_demucs_recipe.py; the file layout is described there.

#include "convert/sha256.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace sinter::convert {

// Bytes to copy as they are: the network's structure, never weights.
struct Literal {
    std::vector<std::byte> bytes;
};

// One weight: 16-bit floats in the original, written as 32-bit floats in the order of `dims`
// (last one fastest), each step along a dimension moving `strides` values in the original.
struct Weight {
    std::uint64_t offset = 0;  // bytes from the start of the original file
    std::vector<std::uint32_t> dims;
    std::vector<std::uint32_t> strides;
    float scale = 1.0f;
};

using Piece = std::variant<Literal, Weight>;

struct Network {
    std::string original;  // file name
    std::uint64_t originalSize = 0;
    Digest originalHash{};
    std::string output;  // file name
    Digest outputHash{};
};

// Networks of one shape share their pieces: only the original file differs.
struct Recipe {
    std::vector<Network> networks;
    std::vector<Piece> pieces;
};

// Throws std::runtime_error when the file is missing, damaged or of another version.
Recipe loadRecipe(const std::filesystem::path& file);

enum class Outcome { converted, alreadyThere };

// Makes one network in `outputDir`. The original must have the recipe's SHA-256, and so must the
// result: otherwise throws std::runtime_error and leaves no new file behind.
Outcome convertNetwork(const Recipe& recipe, const Network& network, const std::filesystem::path& originalsDir,
                       const std::filesystem::path& outputDir);

}  // namespace sinter::convert
