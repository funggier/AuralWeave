#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace auralweave {

enum class ResamplerQuality : int {
    linear = 0,
    balanced = 1,
    high = 2,
    studio = 3
};

/// Bounded, allocation-free (during audio callback), streaming sample-rate
/// converter. Legacy linear behavior stays the default for output routing.
/// The RNNoise paths can opt into anti-aliased polyphase-windowed-sinc FIR.
class StreamResampler final {
public:
    StreamResampler(std::uint32_t source_rate, std::uint16_t source_channels,
                    std::uint32_t output_rate, std::uint16_t output_channels,
                    std::uint32_t buffer_ms = 250,
                    ResamplerQuality quality = ResamplerQuality::linear);
    void reset() noexcept;
    void push(const float* source, std::size_t frames) noexcept;
    std::size_t pop(float* destination, std::size_t frames) noexcept;
    [[nodiscard]] std::uint64_t overrun_frames() const noexcept { return overruns_; }
    [[nodiscard]] std::uint64_t underrun_frames() const noexcept { return underruns_; }
    [[nodiscard]] std::size_t buffered_frames() const noexcept { return length_; }
    /// Group delay in SOURCE frames; the converter is causal.
    [[nodiscard]] double latency_source_frames() const noexcept {
        return taps_ ? (static_cast<double>(taps_) - 1.0) / 2.0 : 0.0;
    }

private:
    [[nodiscard]] float sample(const float* data, std::size_t frames,
                               std::int64_t offset, unsigned channel) const noexcept;
    [[nodiscard]] float fir_sample(const float* data, std::size_t frames,
                                   std::int64_t offset, unsigned channel) const noexcept;
    void write_frame(float left, float right) noexcept;
    void push_matching_pcm(const float* data, std::size_t frames) noexcept;
    void push_fir(const float* data, std::size_t frames) noexcept;

    std::uint32_t source_rate_{};
    std::uint32_t output_rate_{};
    std::uint16_t source_channels_{};
    std::uint16_t output_channels_{};
    std::vector<float> ring_{};
    std::size_t capacity_{};
    std::size_t head_{};
    std::size_t length_{};
    std::uint64_t incoming_{};
    std::uint64_t overruns_{};
    std::uint64_t underruns_{};
    double next_position_{};
    float previous_left_{};
    float previous_right_{};

    std::size_t taps_{};
    static constexpr std::size_t FirPhases = 512;
    std::vector<float> kernels_{};
    std::vector<float> history_{};
};

} // namespace auralweave
