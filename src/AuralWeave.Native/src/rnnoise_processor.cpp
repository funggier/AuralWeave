#include "auralweave/rnnoise_processor.hpp"
#include "rnn_data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <numbers>
#include <stdexcept>
#include <string>

namespace auralweave {
namespace {

bool correct_shape(const RNNModel* model) noexcept {
    if (!model || !model->input_dense || !model->vad_gru ||
        !model->noise_gru || !model->denoise_gru ||
        !model->denoise_output || !model->vad_output) return false;
    // Fixed 42-feature / 22-band front end: validate every layer before use.
    const auto* in = model->input_dense;
    const auto* vad = model->vad_gru;
    const auto* noise = model->noise_gru;
    const auto* denoise = model->denoise_gru;
    const auto* gains = model->denoise_output;
    const auto* vad_out = model->vad_output;
    return in->nb_inputs == 42 && in->nb_neurons > 0 && in->nb_neurons <= 128 &&
        vad->nb_inputs == in->nb_neurons && vad->nb_neurons > 0 &&
        noise->nb_inputs == in->nb_neurons + vad->nb_neurons + 42 &&
        noise->nb_neurons > 0 &&
        denoise->nb_inputs == vad->nb_neurons + noise->nb_neurons + 42 &&
        denoise->nb_neurons > 0 &&
        gains->nb_inputs == denoise->nb_neurons && gains->nb_neurons == 22 &&
        vad_out->nb_inputs == vad->nb_neurons && vad_out->nb_neurons == 1;
}

RNNModel* load_model_file(const std::wstring& path) {
    if (path.empty()) return nullptr; // Built-in Standard
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    if (error || bytes < 100 || bytes > 16ULL * 1024 * 1024)
        throw std::runtime_error("RNNoise model must be a readable file <= 16 MiB");
    FILE* stream = nullptr;
    if (_wfopen_s(&stream, path.c_str(), L"rb") != 0 || !stream)
        throw std::runtime_error("Cannot open RNNoise module model.rnnn");
    RNNModel* model = rnnoise_model_from_file(stream);
    std::fclose(stream);
    if (!model) throw std::runtime_error("Unsupported RNNoise model file format");
    if (!correct_shape(model)) {
        rnnoise_model_free(model);
        throw std::runtime_error("RNNoise model architecture is incompatible");
    }
    return model;
}

float preserved_high_band_gain(float percent) {
    if (!std::isfinite(percent) || percent < 0.0F || percent > 100.0F)
        throw std::invalid_argument("RNNoise high-band mix must be 0..100 percent");
    return percent * 0.01F;
}

} // namespace

ResamplerQuality denoiser_resampler_quality(int quality) {
    switch (quality) {
        case 0: return ResamplerQuality::high;
        case 1: return ResamplerQuality::linear;
        case 2: return ResamplerQuality::balanced;
        case 3: return ResamplerQuality::studio;
        default: throw std::invalid_argument("Invalid denoiser resampling quality");
    }
}

HighBandMixer::HighBandMixer(std::uint32_t rate, std::uint16_t channels,
                             double wet_delay_source_frames)
    : channels_(channels) {
    // Causal Blackman-windowed high-pass (spectral inversion). In the
    // <24-kHz region the processed signal remains the only contributor. User opt-in
    // adds the original >24-kHz content, including any background noise.
    const auto half = static_cast<std::size_t>(
        std::ceil(static_cast<double>(rate) * 0.00033));
    half_ = half;
    taps_ = 2 * half_ + 1;
    lowpass_.resize(taps_);
    history_.resize(taps_ * channels_);
    constexpr double pi = std::numbers::pi;
    const double cutoff = 2.0 * 24000.0 / rate;
    double sum = 0.0;
    for (std::size_t j = 0; j < taps_; ++j) {
        const auto x = static_cast<double>(j) - static_cast<double>(half_);
        const double sinc = std::fabs(x) < 1e-12 ?
            1.0 : std::sin(pi * cutoff * x) / (pi * cutoff * x);
        const double window = 0.42 -
            0.5 * std::cos(2.0 * pi * j / (taps_ - 1)) +
            0.08 * std::cos(4.0 * pi * j / (taps_ - 1));
        lowpass_[j] = static_cast<float>(cutoff * sinc * window);
        sum += lowpass_[j];
    }
    for (auto& value : lowpass_) value = static_cast<float>(value / sum);
    delay_frames_ = static_cast<std::size_t>(std::max(
        0.0, std::round(wet_delay_source_frames - static_cast<double>(half_))));
    delayed_.resize(delay_frames_ * channels_);
    reset();
}

void HighBandMixer::reset() noexcept {
    std::fill(history_.begin(), history_.end(), 0.0F);
    std::fill(delayed_.begin(), delayed_.end(), 0.0F);
    history_pos_ = 0;
    delay_pos_ = 0;
}

void HighBandMixer::process(const float* source, float* result,
                            std::size_t frames) noexcept {
    for (std::size_t i = 0; i < frames; ++i) {
        const auto back = (history_pos_ + taps_ - half_) % taps_;
        for (std::size_t channel = 0; channel < channels_; ++channel) {
            history_[history_pos_ * channels_ + channel] =
                source[i * channels_ + channel];
            double low = 0.0;
            auto at = history_pos_;
            for (std::size_t tap = 0; tap < taps_; ++tap) {
                low += lowpass_[tap] * history_[at * channels_ + channel];
                if (at == 0) at = taps_ - 1;
                else --at;
            }
            const auto dry = history_[back * channels_ + channel];
            const float high = static_cast<float>(dry - low);
            if (delay_frames_) {
                const auto slot = delay_pos_ * channels_ + channel;
                result[i * channels_ + channel] = delayed_[slot];
                delayed_[slot] = high;
            } else result[i * channels_ + channel] = high;
        }
        if (++history_pos_ == taps_) history_pos_ = 0;
        if (delay_frames_ && ++delay_pos_ == delay_frames_) delay_pos_ = 0;
    }
}

void RnnoiseProcessor::ModelDeleter::operator()(RNNModel* model) const noexcept {
    if (model) rnnoise_model_free(model);
}

void RnnoiseProcessor::StateDeleter::operator()(DenoiseState* state) const noexcept {
    if (state) rnnoise_destroy(state);
}

RnnoiseProcessor::RnnoiseProcessor(std::uint32_t sample_rate,
                                   std::uint16_t channels,
                                   const std::wstring& model_path,
                                   int quality, float high_band_percent)
    : channels_(channels),
      high_band_gain_(preserved_high_band_gain(high_band_percent)),
      input_(sample_rate, channels, 48000, channels, 100, denoiser_resampler_quality(quality)),
      output_(48000, channels, sample_rate, channels, 100, denoiser_resampler_quality(quality)),
      model_(load_model_file(model_path)) {
    if (rnnoise_get_frame_size() != 480)
        throw std::runtime_error("Unexpected RNNoise frame size");
    if (sample_rate > 48000 && high_band_gain_ > 0.0F) {
        // 10-ms RNNoise frame adapter plus input/output polyphase group
        // delays in original-rate frames. Dry high band is time-aligned.
        const auto delay = 0.010 * sample_rate +
            input_.latency_source_frames() +
            output_.latency_source_frames() * sample_rate / 48000.0;
        high_band_ = std::make_unique<HighBandMixer>(sample_rate, channels, delay);
    }
    for (std::uint16_t ch = 0; ch < channels_; ++ch) {
        states_[ch].reset(rnnoise_create(model_.get()));
        if (!states_[ch]) throw std::runtime_error("RNNoise state initialization failed");
    }
    reset();
}

RnnoiseProcessor::~RnnoiseProcessor() = default;

bool RnnoiseProcessor::validate_model_file(const std::wstring& path) noexcept {
    if (path.empty()) return false;
    try {
        RnnoiseProcessor processor(48000, 1, path);
        std::array<float, 480> silence{};
        processor.process(silence.data(), silence.size());
        return std::all_of(silence.begin(), silence.end(),
                           [](float sample) { return std::isfinite(sample); });
    } catch (...) {
        return false;
    }
}

void RnnoiseProcessor::reset() noexcept {
    input_.reset();
    output_.reset();
    processed_frames_ = 0;
    for (std::uint16_t ch = 0; ch < channels_; ++ch)
        rnnoise_init(states_[ch].get(), model_.get());

    std::array<float, (480 + 1) * 2> silence{};
    output_.push(silence.data(), 481);
    if (high_band_) high_band_->reset();
}

void RnnoiseProcessor::process(float* audio, std::size_t frames) noexcept {
    if (!audio || frames == 0) return;
    for (std::size_t offset = 0; offset < frames; offset += ChunkFrames) {
        const auto count = std::min(frames - offset, ChunkFrames);
        float* chunk = audio + offset * channels_;
        if (high_band_)
            high_band_->process(chunk, high_band_chunk_.data(), count);
        input_.push(chunk, count);
        while (input_.buffered_frames() >= 480) {
            input_.pop(frame_.data(), 480);
            for (std::uint16_t ch = 0; ch < channels_; ++ch) {
                for (std::size_t i = 0; i < 480; ++i)
                    mono_input_[i] = std::clamp(
                        frame_[i * channels_ + ch] * 32768.0F, -32768.0F, 32767.0F);
                rnnoise_process_frame(states_[ch].get(),
                                      mono_output_.data(), mono_input_.data());
                for (std::size_t i = 0; i < 480; ++i) {
                    const float value = mono_output_[i] / 32768.0F;
                    denoised_[i * channels_ + ch] =
                        std::isfinite(value) ? std::clamp(value, -1.0F, 1.0F) : 0.0F;
                }
            }
            output_.push(denoised_.data(), 480);
        }
        output_.pop(chunk, count);
        if (high_band_) {
            for (std::size_t i = 0; i < count * channels_; ++i)
                chunk[i] = std::clamp(chunk[i] +
                    high_band_gain_ * high_band_chunk_[i], -1.0F, 1.0F);
        }
    }
    processed_frames_ += frames;
}
} // namespace auralweave
