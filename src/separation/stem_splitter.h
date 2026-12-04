#pragma once

// StemSplitter: splits one song into vocals, drums, bass and other on a background thread.
//
//   1. RoFormer (kVocalModel) -> vocals; instrumental = mix - vocals
//   2. htdemucs_ft (4 networks, one at a time) on the instrumental -> drums, bass, other
//   3. vocals += the voice htdemucs_ft still finds in the instrumental
//
// One network is in memory at a time (they don't all fit on an 8 GB GPU).
//
// splitSix() is the opt-in 6-stem split of a song already in 4 stems: htdemucs_6s runs on the
// instrumental (the song minus its vocals stem), and its other, guitar and piano estimates share
// out the 4-stem "other" (separation/wiener_share.h). Vocals, drums and bass stay as they are,
// and the six stems still add up to the four.
//
// Threads:
//   caller (UI) thread - start(), cancel(), progress(), takeResult()
//   splitter thread    - everything else (started by start())
// They share only atomics; the result and error are published by the release-store
// of the final state and read after an acquire-load of it.

#include "separation/onnx_model.h"
#include "separation/planar.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace sinter::separation {

// The vocal model split() uses unless told otherwise: models/<name>.json (+ its .onnx). Any RoFormer
// exported by tools/export/export_roformer.py works (they share one network interface).
// Mel-Band RoFormer, Kimberley Jensen's vocal model (MIT). Changing it changes the stems: bump
// library/stem_cache.h kStemModelVersion.
inline constexpr const char* kVocalModel = "mel_band_roformer_kim";

struct Stems {
    Planar vocals, drums, bass, other;
    Device device = Device::Cpu;  // where the networks ran
    std::string gpuError;         // why the GPU was not used (empty if it was)
    double seconds = 0.0;         // time the split took
    double roformerSeconds = 0.0; // of which inside the RoFormer network
    double demucsSeconds = 0.0;   // of which inside the htdemucs_ft networks
};

// The 6-stem split's result: the 4-stem "other" shared out among these three (they add up to it).
struct SixStems {
    Planar other, guitar, piano;
    Device device = Device::Cpu;
    std::string gpuError;
    double seconds = 0.0;        // time the split took
    double demucsSeconds = 0.0;  // of which inside the htdemucs_6s network
};

class StemSplitter {
public:
    enum class State { Idle, Running, Done, Failed, Cancelled };

    struct Progress {
        State state = State::Idle;
        int step = 0;           // 0 = vocals (RoFormer), 1..4 = htdemucs_ft networks
        double fraction = 0.0;  // 0..1 over the whole split
        std::string error;      // when Failed
    };
    static std::string stepName(int step);

    // `modelsDir` holds the .onnx files and their .json settings.
    explicit StemSplitter(std::filesystem::path modelsDir, DevicePreference device = DevicePreference::Auto);
    ~StemSplitter();  // cancels a running split and waits for it

    StemSplitter(const StemSplitter&) = delete;
    StemSplitter& operator=(const StemSplitter&) = delete;

    // Starts splitting `mix` (stereo, 44.1 kHz). Returns false if a split is already running.
    bool start(Planar mix);
    void cancel();
    Progress progress() const;
    // The stems once state is Done (then back to Idle); nullopt otherwise.
    std::optional<Stems> takeResult();

    // Runs the whole split on the calling thread (used by start() and by tools/tests).
    // `report(step, fraction)` returns false to stop; throws std::runtime_error on errors.
    // `vocalModel`: see kVocalModel.
    static std::optional<Stems> split(const Planar& mix, const std::filesystem::path& modelsDir,
                                      DevicePreference device, const std::function<bool(int, double)>& report,
                                      const std::string& vocalModel = kVocalModel);

    // The 6-stem split (see above) on the calling thread: `instrumental` is the song minus its
    // vocals stem, `other` its 4-stem "other" (both stereo, 44.1 kHz, same length).
    // `report(fraction)` returns false to stop; throws std::runtime_error on errors.
    static std::optional<SixStems> splitSix(const Planar& instrumental, const Planar& other,
                                            const std::filesystem::path& modelsDir, DevicePreference device,
                                            const std::function<bool(double)>& report);

private:
    void run(Planar mix);

    std::filesystem::path modelsDir_;
    DevicePreference device_;
    std::thread thread_;
    std::atomic<bool> cancel_{false};
    std::atomic<State> state_{State::Idle};
    std::atomic<int> step_{0};
    std::atomic<double> fraction_{0.0};
    std::string error_;            // written before state_ = Failed
    std::optional<Stems> result_;  // written before state_ = Done
};

}  // namespace sinter::separation
