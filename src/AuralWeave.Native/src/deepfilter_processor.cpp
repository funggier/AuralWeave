#include "auralweave/deepfilter_processor.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

extern "C" {
    DeepFilterState* aw_df_create_model(std::uint32_t channels, float attenuation_db, std::uint32_t model);
    int aw_df_process(DeepFilterState* state, const float* input, float* output);
    void aw_df_destroy(DeepFilterState* state);
    std::uint32_t aw_df_delay_frames(const DeepFilterState* state);
}

namespace auralweave {

void DeepFilterProcessor::StateDeleter::operator()(DeepFilterState* state) const noexcept {
    aw_df_destroy(state);
}

DeepFilterProcessor::DeepFilterProcessor(std::uint32_t sample_rate, std::uint16_t channels,
                                         float attenuation_db, int quality,
                                         float high_band_percent, DeepFilterModel model)
    : channels_(channels),
      chunk_limit_(std::clamp<std::size_t>(sample_rate / 100, 1, ChunkFrames)),
      high_band_gain_(high_band_percent * 0.01F),
      input_(sample_rate, channels, ModelRate, channels, 100, denoiser_resampler_quality(quality)),
      output_(ModelRate, channels, sample_rate, channels, 100, denoiser_resampler_quality(quality)),
      model_(aw_df_create_model(channels, attenuation_db, static_cast<std::uint32_t>(model))) {
    if (!model_) {
        if (model == DeepFilterModel::low_latency)
            throw std::runtime_error("Cannot initialize DeepFilterNet3 Low. Check the portable models/deepfilter folder.");
        throw std::runtime_error("Cannot initialize the embedded DeepFilterNet3 model");
    }

    // An extra sample covers interpolation across packet boundaries.
    output_.push(frame_.data(), HopFrames + 1);
    if (sample_rate > ModelRate && high_band_gain_ > 0.0F) {
        const auto delay = input_.latency_source_frames() +
            (static_cast<double>(HopFrames + 1 + aw_df_delay_frames(model_.get())) +
             output_.latency_source_frames()) *
            sample_rate / ModelRate;
        high_band_ = std::make_unique<HighBandMixer>(sample_rate, channels, delay);
    }
}

DeepFilterProcessor::~DeepFilterProcessor() = default;

void DeepFilterProcessor::process(float* samples, std::size_t frames) noexcept {
    if (!samples || failed_) return;
    for (std::size_t offset = 0; offset < frames; offset += chunk_limit_) {
        const auto count = std::min(frames - offset, chunk_limit_);
        auto* chunk = samples + offset * channels_;
        input_.push(chunk, count);
        while (input_.buffered_frames() >= HopFrames) {
            input_.pop(frame_.data(), HopFrames);
            for (std::size_t ch = 0; ch < channels_; ++ch) {
                for (std::size_t i = 0; i < HopFrames; ++i)
                    planar_input_[ch * HopFrames + i] = frame_[i * channels_ + ch];
            }
            if (!aw_df_process(model_.get(), planar_input_.data(), planar_output_.data())) {
                // Leave the current and subsequent chunks dry on an inference error.
                failed_ = true;
                return;
            }
            for (std::size_t i = 0; i < HopFrames; ++i) {
                for (std::size_t ch = 0; ch < channels_; ++ch) {
                    const auto value = planar_output_[ch * HopFrames + i];
                    frame_[i * channels_ + ch] =
                        std::isfinite(value) ? std::clamp(value, -1.0F, 1.0F) : 0.0F;
                }
            }
            output_.push(frame_.data(), HopFrames);
        }
        if (high_band_) high_band_->process(chunk, high_band_chunk_.data(), count);
        output_.pop(chunk, count);
        if (high_band_) {
            for (std::size_t i = 0; i < count * channels_; ++i)
                chunk[i] = std::clamp(chunk[i] + high_band_gain_ * high_band_chunk_[i], -1.0F, 1.0F);
        }
    }
}

} // namespace auralweave
