#include "library/model_files.h"

#include <algorithm>
#include <initializer_list>
#include <system_error>

namespace sinter::library {

namespace {

bool allIn(const std::filesystem::path& dir, std::initializer_list<const char*> files)
{
    return std::ranges::all_of(files, [&](const char* file) {
        std::error_code ignored;
        return std::filesystem::is_regular_file(dir / file, ignored);
    });
}

}  // namespace

std::vector<std::string> missingModels(const std::filesystem::path& modelsDir)
{
    std::vector<std::string> missing;
    if (!allIn(modelsDir, {"mel_band_roformer_kim.json", "mel_band_roformer_kim.onnx"})) missing.emplace_back("Vocals");
    if (!allIn(modelsDir, {"htdemucs_ft.json", "htdemucs_ft_drums.onnx", "htdemucs_ft_bass.onnx", "htdemucs_ft_other.onnx",
                           "htdemucs_ft_vocals.onnx", "htdemucs_6s.json", "htdemucs_6s.onnx"}))
        missing.emplace_back("Instruments");
    if (!allIn(modelsDir, {"beat_this_final0.onnx"})) missing.emplace_back("Beats");
    if (!allIn(modelsDir, {"drone_v2.onnx"})) missing.emplace_back("Key");
    return missing;
}

bool hasSectionModels(const std::filesystem::path& modelsDir)
{
    return allIn(modelsDir, {"songformer_muq_mel.onnx", "songformer_muq_front.onnx", "songformer_muq_encoder.onnx",
                             "songformer_musicfm_mel.onnx", "songformer_musicfm_front.onnx", "songformer_musicfm_encoder.onnx",
                             "songformer_head.onnx"});
}

}  // namespace sinter::library
