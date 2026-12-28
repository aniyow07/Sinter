#include "library/library.h"
#include "library/model_files.h"

#include <doctest/doctest.h>

#include <fstream>

using namespace sinter::library;
namespace fs = std::filesystem;
using Names = std::vector<std::string>;

TEST_CASE("missing models are named, and sections are optional")
{
    const fs::path dir = fs::temp_directory_path() / "sinter_test_model_files";
    fs::remove_all(dir);
    CHECK(missingModels(dir) == Names{"Vocals", "Instruments", "Beats", "Key"});  // no folder at all
    CHECK_FALSE(hasSectionModels(dir));

    fs::create_directories(dir);
    const auto add = [&](std::initializer_list<const char*> files) {
        for (const char* file : files) std::ofstream(dir / file) << "x";
    };
    add({"mel_band_roformer_kim.json", "mel_band_roformer_kim.onnx", "beat_this_final0.onnx", "drone_v2.onnx", "htdemucs_ft.json",
         "htdemucs_ft_drums.onnx", "htdemucs_ft_bass.onnx", "htdemucs_ft_other.onnx", "htdemucs_6s.json", "htdemucs_6s.onnx"});
    CHECK(missingModels(dir) == Names{"Instruments"});  // one of its networks is not there
    add({"htdemucs_ft_vocals.onnx"});
    CHECK(missingModels(dir).empty());
    CHECK_FALSE(Library::defaultSettings(dir, dir).sections);  // so songs do not wait for them

    add({"songformer_muq_mel.onnx", "songformer_muq_front.onnx", "songformer_muq_encoder.onnx", "songformer_musicfm_mel.onnx",
         "songformer_musicfm_front.onnx", "songformer_musicfm_encoder.onnx", "songformer_head.onnx"});
    CHECK(hasSectionModels(dir));
    CHECK(Library::defaultSettings(dir, dir).sections);
    fs::remove_all(dir);
}
