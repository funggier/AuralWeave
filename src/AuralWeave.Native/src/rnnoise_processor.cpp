#include "auralweave/rnnoise_processor.hpp"
#include "rnn_data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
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

} // namespace

void RnnoiseProcessor::ModelDeleter::operator()(RNNModel* model) const noexcept {
    if (model) rnnoise_model_free(model);
}

void RnnoiseProcessor::StateDeleter::operator()(DenoiseState* state) const noexcept {
    if (state) rnnoise_destroy(state);
}

RnnoiseProcessor::RnnoiseProcessor(std::uint32_t sample_rate,
                                   std::uint16_t channels,
                                   const std::wstring& model_path)
    : channels_(channels),
      input_(sample_rate, channels, 48000, channels, 100),
      output_(48000, channels, sample_rate, channels, 100),
      model_(load_model_file(model_path)) {
    if (rnnoise_get_frame_size() != 480)
        throw std::runtime_error("Unexpected RNNoise frame size");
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
}

void RnnoiseProcessor::process(float* audio, std::size_t frames) noexcept {
    if (!audio || frames == 0) return;
    input_.push(audio, frames);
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
    output_.pop(audio, frames);
    processed_frames_ += frames;
}
} // namespace auralweave
