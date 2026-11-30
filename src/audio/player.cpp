#include "audio/player.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>

namespace sinter {

namespace {
constexpr double kFadeSeconds = 0.010;

std::string fileNameOf(const std::string& utf8Path)
{
    const std::filesystem::path p(std::u8string(utf8Path.begin(), utf8Path.end()));
    const auto name = p.filename().u8string();
    return std::string(name.begin(), name.end());
}
} // namespace

Player::~Player()
{
    // The audio thread has stopped, so its fields are safe to touch here.
    if (pending_.valid()) pending_.wait();
    delete songToSend_;
    delete song_;
    delete nextSong_;
    for (int i = 0; i < retireBacklogCount_; ++i) delete retireBacklog_[static_cast<size_t>(i)];
    Command cmd;
    while (commands_.tryPop(cmd)) delete cmd.song;
    AudioData* old = nullptr;
    while (retired_.tryPop(old)) delete old;
}

// ---------------------------------------------------------------------------
// Main thread
// ---------------------------------------------------------------------------

void addClicks(AudioData& audio, std::span<const Player::Click> clicks)
{
    if (audio.channels.empty() || audio.sampleRate <= 0.0) return;
    const double rate = audio.sampleRate;
    const auto length = static_cast<std::int64_t>(audio.channels[0].size());
    const auto clickLength = static_cast<std::int64_t>(0.12 * rate);
    constexpr double kTwoPi = 6.283185307179586;
    for (const auto& click : clicks) {
        // Beat 1: a long, loud, high beep. Other beats: a short, quiet tick.
        const double frequency = click.beatOne ? 2000.0 : 1000.0;
        const double level = click.beatOne ? 0.8 : 0.2;
        const double decay = click.beatOne ? 0.040 : 0.005;
        const auto start = static_cast<std::int64_t>(std::llround(click.seconds * rate));
        for (std::int64_t i = 0; i < clickLength; ++i) {
            const std::int64_t at = start + i;
            if (at < 0 || at >= length) continue;
            const double t = static_cast<double>(i) / rate;
            const auto v = static_cast<float>(level * std::exp(-t / decay) * std::sin(kTwoPi * frequency * t));
            for (auto& channel : audio.channels) channel[static_cast<size_t>(at)] += v;
        }
    }
}

void addKeyTone(AudioData& audio, int key, double tuningCents)
{
    if (audio.channels.empty() || audio.sampleRate <= 0.0 || key < 0 || key >= 24) return;
    const int tonic = key / 2;
    const bool minor = key % 2 != 0;
    // C3 = 130.81 Hz; A440 is 21 semitones above C3.
    const double root = 440.0 * std::pow(2.0, (tonic - 21) / 12.0 + tuningCents / 1200.0);
    const double freqs[] = {root, root * std::pow(2.0, (minor ? 3 : 4) / 12.0), root * std::pow(2.0, 7 / 12.0)};
    const double rate = audio.sampleRate;
    const size_t length = audio.channels[0].size();
    const double fade = 0.05 * rate;
    constexpr double kTwoPi = 6.283185307179586;
    for (size_t i = 0; i < length; ++i) {
        const double t = static_cast<double>(i) / rate;
        double v = 0.0;
        for (const double f : freqs) v += std::sin(kTwoPi * f * t);
        const double envelope = std::min({1.0, static_cast<double>(i) / fade, static_cast<double>(length - i) / fade});
        const auto sample = static_cast<float>(0.07 * envelope * v);
        for (auto& channel : audio.channels) channel[i] += sample;
    }
}

void Player::load(const std::string& utf8Path, float gain, std::function<void(AudioData&)> addToSong)
{
    if (isLoading()) return;

    const double targetRate = deviceRate_.load();
    pendingName_ = fileNameOf(utf8Path);
    pending_ = std::async(std::launch::async, [utf8Path, targetRate, gain, addToSong = std::move(addToSong)] {
        DecodeResult result = decodeAudioFile(utf8Path);
        if (result.audio && gain != 1.0f)
            for (auto& channel : result.audio->channels)
                for (float& v : channel) v *= gain;
        if (result.audio && targetRate > 0.0 && result.audio->sampleRate != targetRate)
            *result.audio = resample(*result.audio, targetRate);
        if (result.audio && addToSong) addToSong(*result.audio);
        return result;
    });
}

void Player::play() { send(Command::Type::Play); }
void Player::pause() { send(Command::Type::Pause); }
void Player::stop() { send(Command::Type::Stop); }

void Player::seek(double seconds)
{
    const double rate = deviceRate_.load(std::memory_order_relaxed);
    if (rate <= 0.0) return;
    send(Command::Type::Seek, static_cast<std::int64_t>(std::max(0.0, seconds) * rate));
}

void Player::send(Command::Type type, std::int64_t frame)
{
    Command cmd;
    cmd.type = type;
    cmd.frame = frame;
    commands_.tryPush(cmd); // a full queue (64 unprocessed clicks) drops this one
}

void Player::update()
{
    // Free songs the audio thread has finished with.
    AudioData* old = nullptr;
    while (retired_.tryPop(old)) delete old;

    // A finished load becomes a song to send.
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        DecodeResult result = pending_.get();
        if (result.audio) {
            delete songToSend_; // only if an earlier one never got through
            durationSeconds_ = result.audio->durationSeconds();
            songToSend_ = result.audio.release();
            fileName_ = pendingName_;
            error_.clear();
            state_ = State::Ready;
        } else {
            error_ = result.error;
            if (fileName_.empty()) state_ = State::Failed; // else keep playing the current song
        }
    }

    if (songToSend_ != nullptr) {
        Command cmd;
        cmd.type = Command::Type::SetSong;
        cmd.song = songToSend_;
        if (commands_.tryPush(cmd)) songToSend_ = nullptr;
    }
}

Player::Status Player::status() const
{
    Status s;
    s.state = isLoading() ? State::Loading : state_;
    s.fileName = isLoading() ? pendingName_ : fileName_;
    s.error = error_;
    s.playing = playing_.load(std::memory_order_relaxed);
    s.durationSeconds = durationSeconds_;
    const double rate = deviceRate_.load(std::memory_order_relaxed);
    if (rate > 0.0) s.positionSeconds = static_cast<double>(positionFrames_.load(std::memory_order_relaxed)) / rate;
    return s;
}

// ---------------------------------------------------------------------------
// Audio thread
// ---------------------------------------------------------------------------

void Player::prepare(double sampleRate, int)
{
    deviceRate_.store(sampleRate);
    gain_.prepare(sampleRate, kFadeSeconds);
    gain_.reset(0.0f);
}

void Player::retire(AudioData* song) noexcept
{
    if (song == nullptr) return;
    if (retireBacklogCount_ < static_cast<int>(retireBacklog_.size()))
        retireBacklog_[static_cast<size_t>(retireBacklogCount_++)] = song;
    // else: cannot happen in practice (one load at a time, the main thread drains
    // every frame). The song would leak rather than be freed on the audio thread.
}

void Player::flushRetired() noexcept
{
    int kept = 0;
    for (int i = 0; i < retireBacklogCount_; ++i) {
        AudioData* song = retireBacklog_[static_cast<size_t>(i)];
        if (!retired_.tryPush(song)) retireBacklog_[static_cast<size_t>(kept++)] = song;
    }
    retireBacklogCount_ = kept;
}

void Player::render(float* const* out, int numChannels, int numFrames) noexcept
{
    Command cmd;
    while (commands_.tryPop(cmd)) {
        switch (cmd.type) {
        case Command::Type::Play:
            wantPlaying_ = true;
            if (song_ != nullptr && position_ >= song_->numFrames()) position_ = 0; // silent at the end
            break;
        case Command::Type::Pause:
            wantPlaying_ = false;
            break;
        case Command::Type::Stop:
            wantPlaying_ = false;
            seekWhenSilent_ = 0;
            break;
        case Command::Type::Seek:
            seekWhenSilent_ = cmd.frame;
            break;
        case Command::Type::SetSong:
            retire(nextSong_); // a newer song replaces one still waiting
            nextSong_ = cmd.song;
            break;
        case Command::Type::None:
            break;
        }
    }

    // Changes that would click are made only once the fade-out has reached silence.
    if (gain_.isSettled() && gain_.current() == 0.0f) {
        if (nextSong_ != nullptr) {
            retire(song_);
            song_ = nextSong_;
            nextSong_ = nullptr;
            position_ = 0;
            seekWhenSilent_ = -1;
        }
        if (seekWhenSilent_ >= 0) {
            position_ = song_ != nullptr ? std::min(seekWhenSilent_, song_->numFrames()) : 0;
            seekWhenSilent_ = -1;
        }
    }
    flushRetired();

    const bool audible = wantPlaying_ && song_ != nullptr && nextSong_ == nullptr && seekWhenSilent_ < 0;
    gain_.setTarget(audible ? 1.0f : 0.0f);

    if (song_ != nullptr) {
        const auto songFrames = song_->numFrames();
        const int songChannels = song_->numChannels();
        for (int i = 0; i < numFrames; ++i) {
            const float g = gain_.next();
            if (g == 0.0f && gain_.isSettled()) break; // silent and staying silent: hold position
            if (position_ >= songFrames) {             // reached the end
                wantPlaying_ = false;
                gain_.reset(0.0f);
                break;
            }
            for (int ch = 0; ch < numChannels; ++ch) {
                // Mono songs play on every output; extra outputs repeat the last song channel.
                const int src = ch < songChannels ? ch : songChannels - 1;
                out[ch][i] += g * song_->channels[static_cast<size_t>(src)][static_cast<size_t>(position_)];
            }
            ++position_;
        }
    }

    positionFrames_.store(position_, std::memory_order_relaxed);
    playing_.store(wantPlaying_ && song_ != nullptr, std::memory_order_relaxed);
}

} // namespace sinter
