#include "auralweave/audio_resampler.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace auralweave {

StreamResampler::StreamResampler(std::uint32_t source_rate, std::uint16_t source_channels,
                                 std::uint32_t output_rate, std::uint16_t output_channels,
                                 std::uint32_t buffer_ms, ResamplerQuality quality)
    : source_rate_(source_rate), output_rate_(output_rate),
      source_channels_(source_channels), output_channels_(output_channels) {
    if (source_rate < 8000 || source_rate > 384000 || output_rate < 8000 ||
        output_rate > 384000 || (source_channels != 1 && source_channels != 2) ||
        (output_channels != 1 && output_channels != 2) ||
        buffer_ms < 20 || buffer_ms > 1000 ||
        quality < ResamplerQuality::linear || quality > ResamplerQuality::studio)
        throw std::invalid_argument("Unsupported rate/channel/quality/buffer configuration");
    capacity_ = std::max<std::size_t>(2, static_cast<std::size_t>(output_rate) * buffer_ms / 1000);
    ring_.resize(capacity_ * output_channels_);

    if (quality != ResamplerQuality::linear && source_rate_ != output_rate_) {
        const std::size_t base = quality == ResamplerQuality::balanced ? 32 :
                                 quality == ResamplerQuality::high ? 64 : 96;
        const std::size_t decimation = (source_rate_ + output_rate_ - 1) / output_rate_;
        taps_ = base * decimation;
        history_.resize(taps_ * source_channels_);
        kernels_.resize(FirPhases * taps_);
        // Anti-alias filter: preserve passband up to 92% of the lower Nyquist.
        // Blackman window gives strong rejection without adaptive DSP settings.
        const double cutoff = 0.92 * std::min(1.0,
            static_cast<double>(output_rate_) / static_cast<double>(source_rate_));
        constexpr auto pi = std::numbers::pi;
        const double delay = (static_cast<double>(taps_) - 1.0) * 0.5;
        for (std::size_t phase = 0; phase < FirPhases; ++phase) {
            const double fraction = static_cast<double>(phase) / FirPhases;
            double total = 0.0;
            for (std::size_t tap = 0; tap < taps_; ++tap) {
                const double x = (static_cast<double>(tap) - delay - fraction) * cutoff;
                const double sinc = std::fabs(x) < 1e-12 ? 1.0 : std::sin(pi * x) / (pi * x);
                const double w = 0.42 - 0.5 * std::cos(2.0 * pi * tap / (taps_ - 1))
                                       + 0.08 * std::cos(4.0 * pi * tap / (taps_ - 1));
                const float coefficient = static_cast<float>(cutoff * sinc * w);
                kernels_[phase * taps_ + tap] = coefficient;
                total += coefficient;
            }
            // Unity gain at DC for every fractional phase.
            if (std::fabs(total) < 1e-12) throw std::runtime_error("Invalid FIR coefficients");
            for (std::size_t tap = 0; tap < taps_; ++tap)
                kernels_[phase * taps_ + tap] =
                    static_cast<float>(kernels_[phase * taps_ + tap] / total);
        }
    }
}

void StreamResampler::reset() noexcept {
    std::fill(ring_.begin(), ring_.end(), 0.0F);
    std::fill(history_.begin(), history_.end(), 0.0F);
    head_ = 0;
    length_ = 0;
    incoming_ = 0;
    overruns_ = 0;
    underruns_ = 0;
    next_position_ = 0.0;
    previous_left_ = 0.0F;
    previous_right_ = 0.0F;
}

float StreamResampler::sample(const float* data, std::size_t frames,
                              std::int64_t offset, unsigned channel) const noexcept {
    if (offset < 0)
        return channel == 0 ? previous_left_ : previous_right_;
    if (static_cast<std::size_t>(offset) >= frames) return 0.0F;
    const auto i = static_cast<std::size_t>(offset) * source_channels_;
    if (source_channels_ == 1) return data[i];
    return data[i + channel];
}

float StreamResampler::fir_sample(const float* data, std::size_t frames,
                                  std::int64_t offset, unsigned channel) const noexcept {
    if (offset < 0) {
        const auto position = static_cast<std::int64_t>(taps_) + offset;
        if (position < 0) return 0.0F;
        return history_[static_cast<std::size_t>(position) * source_channels_ +
                        (source_channels_ == 1 ? 0 : channel)];
    }
    if (static_cast<std::size_t>(offset) >= frames) return 0.0F;
    return data[static_cast<std::size_t>(offset) * source_channels_ +
                (source_channels_ == 1 ? 0 : channel)];
}

void StreamResampler::write_frame(float left, float right) noexcept {
    if (length_ == capacity_) {
        if (++head_ == capacity_) head_ = 0;
        --length_;
        ++overruns_;
    }
    auto at = head_ + length_;
    if (at >= capacity_) at -= capacity_;
    if (output_channels_ == 1)
        ring_[at] = std::clamp((left + right) * 0.5F, -1.0F, 1.0F);
    else {
        ring_[at * 2] = std::clamp(left, -1.0F, 1.0F);
        ring_[at * 2 + 1] = std::clamp(right, -1.0F, 1.0F);
    }
    ++length_;
}

void StreamResampler::push_matching_pcm(const float* data, std::size_t frames) noexcept {
    if (frames > capacity_) {
        const auto skipped = frames - capacity_;
        data += skipped * output_channels_;
        overruns_ += skipped;
        frames = capacity_;
    }
    const auto dropped = length_ - std::min(length_, capacity_ - frames);
    head_ = (head_ + dropped) % capacity_;
    length_ -= dropped;
    overruns_ += dropped;

    const auto tail = (head_ + length_) % capacity_;
    const auto first_samples = std::min(frames, capacity_ - tail) * output_channels_;
    const auto clamp_sample = [](float value) { return std::clamp(value, -1.0F, 1.0F); };
    std::transform(data, data + first_samples, ring_.data() + tail * output_channels_, clamp_sample);
    std::transform(data + first_samples, data + frames * output_channels_, ring_.data(), clamp_sample);
    length_ += frames;
}

void StreamResampler::push_fir(const float* data, std::size_t frames) noexcept {
    const auto begin = static_cast<std::int64_t>(incoming_);
    const auto end = begin + static_cast<std::int64_t>(frames);
    const double step = static_cast<double>(source_rate_) / output_rate_;
    while (next_position_ < static_cast<double>(end)) {
        const auto floor_position = static_cast<std::int64_t>(next_position_);
        const double fraction = next_position_ - static_cast<double>(floor_position);
        const std::size_t phase = std::min<std::size_t>(
            FirPhases - 1, static_cast<std::size_t>(fraction * FirPhases));
        const float* coefficients = kernels_.data() + phase * taps_;
        const auto first = floor_position - static_cast<std::int64_t>(taps_) + 1 - begin;
        double left = 0.0;
        double right = 0.0;
        for (std::size_t tap = 0; tap < taps_; ++tap) {
            const auto offset = first + static_cast<std::int64_t>(tap);
            left += coefficients[tap] * fir_sample(data, frames, offset, 0);
            if (source_channels_ == 2)
                right += coefficients[tap] * fir_sample(data, frames, offset, 1);
        }
        if (source_channels_ == 1) right = left;
        write_frame(static_cast<float>(left), static_cast<float>(right));
        next_position_ += step;
    }

    // Retain exactly taps_ samples from preceding input for block continuity.
    const auto retained = std::min<std::size_t>(frames, taps_);
    if (retained < taps_) {
        std::move(history_.begin() + retained * source_channels_, history_.end(),
                  history_.begin());
    }
    std::copy_n(data + (frames - retained) * source_channels_, retained * source_channels_,
                history_.end() - retained * source_channels_);
    incoming_ += frames;
}

void StreamResampler::push(const float* data, std::size_t frames) noexcept {
    if (!data || !frames) return;
    if (source_rate_ == output_rate_ && source_channels_ == output_channels_) {
        push_matching_pcm(data, frames);
        return;
    }
    if (taps_) {
        push_fir(data, frames);
        return;
    }
    const auto begin = static_cast<std::int64_t>(incoming_);
    const auto end = begin + static_cast<std::int64_t>(frames);
    const auto step = static_cast<double>(source_rate_) / static_cast<double>(output_rate_);
    // Original low-cost linear interpolation, available for legacy behavior.
    while (next_position_ < static_cast<double>(end - 1)) {
        const auto lower = static_cast<std::int64_t>(std::floor(next_position_));
        if (lower < begin - 1) {
            next_position_ = static_cast<double>(begin - 1);
            continue;
        }
        const auto pos = lower - begin;
        const float fraction = static_cast<float>(next_position_ - static_cast<double>(lower));
        const float a_left = sample(data, frames, pos, 0);
        const float b_left = sample(data, frames, pos + 1, 0);
        const float a_right = source_channels_ == 2 ? sample(data, frames, pos, 1) : a_left;
        const float b_right = source_channels_ == 2 ? sample(data, frames, pos + 1, 1) : b_left;
        write_frame(a_left + (b_left - a_left) * fraction,
                    a_right + (b_right - a_right) * fraction);
        next_position_ += step;
    }
    previous_left_ = data[(frames - 1) * source_channels_];
    previous_right_ = source_channels_ == 2
        ? data[(frames - 1) * source_channels_ + 1] : previous_left_;
    incoming_ += frames;
}

std::size_t StreamResampler::pop(float* destination, std::size_t frames) noexcept {
    if (!destination || !frames) return 0;
    const auto take = std::min(frames, length_);
    const auto first = std::min(take, capacity_ - head_);
    std::copy_n(ring_.data() + head_ * output_channels_, first * output_channels_, destination);
    std::copy_n(ring_.data(), (take - first) * output_channels_, destination + first * output_channels_);
    std::fill(destination + take * output_channels_,
              destination + frames * output_channels_, 0.0F);
    head_ = (head_ + take) % capacity_;
    length_ -= take;
    underruns_ += frames - take;
    return take;
}

} // namespace auralweave
