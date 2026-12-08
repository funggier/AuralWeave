#pragma once
#include "auralweave/rnnoise_processor.hpp"

struct DeepFilterState;

namespace auralweave {

enum class DeepFilterModel : std::uint32_t { standard = 0, low_latency = 1 };

/// Adapts device packets to the DeepFilterNet3 model's planar 48 kHz frames.
class DeepFilterProcessor final {
public:
    DeepFilterProcessor(std::uint32_t sample_rate, std::uint16_t channels,
                        float attenuation_db, int quality, float high_band_percent,
                        DeepFilterModel model = DeepFilterModel::standard);
    ~DeepFilterProcessor();
    void process(float* samples, std::size_t frames) noexcept;

private:
    struct StateDeleter {
        void operator()(DeepFilterState* state) const noexcept;
    };

    static constexpr std::uint32_t ModelRate = 48000;
    static constexpr std::size_t HopFrames = 480;
    static constexpr std::size_t ChunkFrames = 2048;
    std::uint16_t channels_;
    std::size_t chunk_limit_;
    float high_band_gain_;
    StreamResampler input_;
    StreamResampler output_;
    std::unique_ptr<HighBandMixer> high_band_;
    std::unique_ptr<DeepFilterState, StateDeleter> model_;
    bool failed_{};
    std::array<float, ChunkFrames * 2> high_band_chunk_{};
    std::array<float, (HopFrames + 1) * 2> frame_{};
    std::array<float, HopFrames * 2> planar_input_{};
    std::array<float, HopFrames * 2> planar_output_{};
};

} // namespace auralweave
