#pragma once
#include "auralweave/audio_resampler.hpp"
#include "rnnoise.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace auralweave {

[[nodiscard]] ResamplerQuality denoiser_resampler_quality(int option);

/// Optional dry ultrahigh-frequency component, high-passed above the denoiser
/// Nyquist region and delayed to align with the wet processed stream.
/// This inherently restores high-frequency *noise* as well as signal.
class HighBandMixer final {
public:
    HighBandMixer(std::uint32_t sample_rate, std::uint16_t channels,
                  double wet_delay_source_frames);
    void reset() noexcept;
    void process(const float* raw, float* high_band, std::size_t frames) noexcept;
private:
    std::uint16_t channels_{};
    std::size_t taps_{};
    std::size_t half_{};
    std::size_t history_pos_{};
    std::size_t delay_pos_{};
    std::size_t delay_frames_{};
    std::vector<float> lowpass_{};
    std::vector<float> history_{};
    std::vector<float> delayed_{};
};

/// Real-time RNNoise denoiser: model inference always uses 480 samples/channel
/// at 48 kHz. Input/output rate is independently converted with configurable
/// quality. All DSP memory/kernel setup occurs in the constructor.
class RnnoiseProcessor final {
public:
    // quality: 0=High FIR (default), 1=legacy linear, 2=Balanced FIR,
    // 3=Maximum FIR. high_band_percent: continuous 0..100; 0=Off.
    RnnoiseProcessor(std::uint32_t sample_rate, std::uint16_t channels,
                     const std::wstring& model_path = {},
                     int quality = 0, float high_band_percent = 0.0F);
    static bool validate_model_file(const std::wstring& path) noexcept;
    ~RnnoiseProcessor();
    RnnoiseProcessor(const RnnoiseProcessor&) = delete;
    RnnoiseProcessor& operator=(const RnnoiseProcessor&) = delete;

    void reset() noexcept;
    void process(float* interleaved_audio, std::size_t frames) noexcept;
    [[nodiscard]] std::uint64_t processed_frames() const noexcept {
        return processed_frames_;
    }
    [[nodiscard]] std::uint64_t underflow_frames() const noexcept {
        return output_.underrun_frames();
    }
    [[nodiscard]] std::uint32_t added_latency_ms() const noexcept { return 10; }

private:
    struct StateDeleter {
        void operator()(DenoiseState* state) const noexcept;
    };
    using StatePtr = std::unique_ptr<DenoiseState, StateDeleter>;
    struct ModelDeleter {
        void operator()(RNNModel* model) const noexcept;
    };
    using ModelPtr = std::unique_ptr<RNNModel, ModelDeleter>;

    static constexpr std::size_t ChunkFrames = 2048;
    const std::uint16_t channels_;
    const float high_band_gain_;
    StreamResampler input_;
    StreamResampler output_;
    std::unique_ptr<HighBandMixer> high_band_;
    std::array<float, ChunkFrames * 2> high_band_chunk_{};
    // Must outlive every RNNoise state referring to its weights.
    ModelPtr model_;
    StatePtr states_[2];
    std::array<float, 480 * 2> frame_{};
    std::array<float, 480 * 2> denoised_{};
    std::array<float, 480> mono_input_{};
    std::array<float, 480> mono_output_{};
    std::uint64_t processed_frames_{};
};

} // namespace auralweave
