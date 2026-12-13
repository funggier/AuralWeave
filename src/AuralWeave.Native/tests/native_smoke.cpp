#include "auralweave/route_graph.hpp"
#include "auralweave/audio_resampler.hpp"
#include "auralweave/rnnoise_processor.hpp"
#include "auralweave/filter_chain.hpp"
#include "auralweave/vst2_plugin.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace auralweave;

static void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
    std::cout << "PASS: " << message << "\n";
}

static double tone_level(const std::vector<float>& signal, unsigned rate, double frequency) {
    double real = 0.0, imaginary = 0.0;
    const auto start = signal.size() / 2;
    for (std::size_t i = start; i < signal.size(); ++i) {
        const auto angle = 2.0 * std::numbers::pi * frequency * i / rate;
        real += signal[i] * std::cos(angle);
        imaginary += signal[i] * std::sin(angle);
    }
    return 2.0 * std::hypot(real, imaginary) / (signal.size() - start);
}

static std::vector<float> tone(unsigned rate, double frequency) {
    std::vector<float> samples(rate / 2);
    for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = 0.1F * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency * i / rate));
    return samples;
}

static void check_deepfilter() {
    constexpr auto kind = FilterKind::deepfilternet3;
    const std::array<float, 4> dry{.13F, -.27F, .04F, -.03F};
    auto bypassed = dry;
    FilterChain bypass(192000, 2, {{kind, 0.0F, true, {0, 0, 1, 1}},
                                  {kind, 24.0F, false, {0, 0, 1, 1}}});
    bypass.process(bypassed.data(), 2);
    expect(bypassed == dry, "disabled and 0 dB DeepFilterNet3 stages bypass exactly");
    expect(!valid_filter_spec({kind, 101.0F}) &&
           !valid_filter_spec({kind, 24.0F, true, {0.0F, -0.1F}}),
           "DeepFilterNet3 rejects out-of-range attenuation and high-band mix");

    for (const auto rate : {48000U, 192000U}) {
        FilterChain chain(rate, 2, {{kind, 24.0F, true}});
        const std::size_t frames = rate / 2;
        std::vector<float> samples(frames * 2);
        std::uint32_t rng = 42;
        double dry_energy = 0.0;
        for (std::size_t i = 0; i < frames; ++i) {
            rng = rng * 1664525U + 1013904223U;
            const auto value = (static_cast<float>(rng >> 16) / 32768.0F - 1.0F) * 0.1F;
            samples[2 * i] = value;
            if (i >= frames / 2) dry_energy += static_cast<double>(value) * value;
        }
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t offset = 0; offset < frames;) {
            const auto count = std::min(frames - offset, std::size_t{377});
            chain.process(samples.data() + offset * 2, count);
            offset += count;
        }
        const auto elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        double wet_energy = 0.0;
        for (std::size_t i = frames / 2; i < frames; ++i) {
            const auto value = samples[2 * i];
            if (!std::isfinite(value) || std::fabs(samples[2 * i + 1]) > 1e-6F)
                throw std::runtime_error("DeepFilterNet3 invalid stereo output");
            wet_energy += static_cast<double>(value) * value;
        }
        std::cout << "DeepFilterNet3 stereo " << rate << " Hz: 500 ms of audio in "
                  << elapsed << " ms; noise RMS ratio " << std::sqrt(wet_energy / dry_energy) << "\n";
        expect(wet_energy > 0.0 && wet_energy < dry_energy * 0.49,
               "DeepFilterNet3 reduces noise and preserves channel separation");
    }

    auto dry_high = tone(192000, 36000.0);
    auto mixed_high = dry_high;
    FilterChain suppressed(192000, 1, {{kind, 24.0F, true}});
    FilterChain mixed(192000, 1, {{kind, 24.0F, true, {0.0F, 100.0F}}});
    suppressed.process(dry_high.data(), dry_high.size());
    mixed.process(mixed_high.data(), mixed_high.size());
    expect(tone_level(dry_high, 192000, 36000.0) < 0.005 &&
           tone_level(mixed_high, 192000, 36000.0) > 0.09,
           "DeepFilterNet3 high-band mix restores a 36 kHz tone at 192 kHz");
}

static void check_denoiser_channel_modes() {
    constexpr unsigned rate = 48000;
    auto left = tone(rate, 830.0);
    const auto right = tone(rate, 1650.0);
    std::vector<float> stereo(left.size() * 2);
    for (std::size_t frame = 0; frame < left.size(); ++frame) {
        stereo[frame * 2] = left[frame];
        stereo[frame * 2 + 1] = right[frame];
        left[frame] = (left[frame] + right[frame]) * 0.5F;
    }
    for (const auto spec : {FilterSpec{FilterKind::rnnoise, 0.0F, true, {0, 0, 1}},
                            FilterSpec{FilterKind::deepfilternet3, 24.0F, true, {0, 0, 1}},
                            FilterSpec{FilterKind::deepfilternet3, 24.0F, true, {0, 0, 1, 1}}}) {
        FilterChain mix(rate, 2, {spec});
        FilterChain reference(rate, 1, {spec});
        auto mixed = stereo;
        auto mono = left;
        for (std::size_t offset = 0; offset < mono.size();) {
            const auto size = std::min(mono.size() - offset, std::size_t{273});
            mix.process(mixed.data() + offset * 2, size);
            reference.process(mono.data() + offset, size);
            offset += size;
        }
        bool matches = true;
        for (std::size_t frame = 0; frame < mono.size(); ++frame) {
            matches = matches && std::fabs(mixed[frame * 2] - mono[frame]) < 1e-6F &&
                mixed[frame * 2] == mixed[frame * 2 + 1];
        }
        expect(matches && std::any_of(mono.begin(), mono.end(), [](float value) {
            return std::fabs(value) > 0.0005F;
        }), "Mono denoising matches one model fed the L/R average and duplicates its output");
    }
}

static void check_deepfilter_low_delay() {
    constexpr unsigned rate = 48000;
    constexpr auto kind = FilterKind::deepfilternet3;
    constexpr std::size_t impulse_frame = 1024;
    const auto measure = [](float model) {
        FilterChain chain(rate, 2, {{kind, 0.5F, true, {0, 0, 0, model}}});
        std::vector<float> audio(4096 * 2);
        audio[impulse_frame * 2] = 0.5F;
        chain.process(audio.data(), audio.size() / 2);
        std::size_t peak_at = 0;
        float peak = 0.0F;
        for (std::size_t frame = 0; frame < audio.size() / 2; ++frame) {
            const auto magnitude = std::fabs(audio[2 * frame]);
            if (magnitude > peak) {
                peak = magnitude;
                peak_at = frame;
            }
            if (!std::isfinite(magnitude) || std::fabs(audio[2 * frame + 1]) > 1e-6F)
                throw std::runtime_error("Expected independent stereo channels for DeepFilterNet3");
        }
        expect(peak > 0.1F && peak_at >= impulse_frame, "DeepFilterNet3 preserves a measurable impulse");
        return peak_at - impulse_frame;
    };
    const auto standard = measure(0.0F);
    const auto low = measure(1.0F);
    std::cout << "DeepFilterNet3 standard / Low DSP delay at 48 kHz: "
              << standard << " / " << low << " samples\n";
    expect(low > 0 && standard == low + 960,
           "DeepFilterNet3 Low reduces the measured stereo DSP delay by 20 ms");
}

static void check_voice_filters() {
    const std::array<float, 4> input{.13F, -.27F, .8F, -.45F};
    auto bypassed = input;
    FilterChain bypass(48000, 2, {
        {FilterKind::equalizer, 0.0F, true},
        {FilterKind::equalizer_5_band, 0.0F, true},
        {FilterKind::equalizer_7_band, 0.0F, true},
        {FilterKind::equalizer_7_band, 12.0F, false, {4.0F}}
    });
    bypass.process(bypassed.data(), 2);
    expect(bypassed == input, "flat and disabled EQ stages preserve exact samples");

    for (const auto [frequency, spec] : std::array{
         std::pair{40.0, FilterSpec{FilterKind::equalizer, 6.0F, true}},
         std::pair{1000.0, FilterSpec{FilterKind::equalizer, 0.0F, true, {-6.0F}}},
         std::pair{14000.0, FilterSpec{FilterKind::equalizer, 0.0F, true, {0.0F, 6.0F}}}}) {
        auto samples = tone(48000, frequency);
        FilterChain equalizer(48000, 1, {spec});
        equalizer.process(samples.data(), samples.size());
        const auto expected = frequency == 1000.0 ? 0.05 : 0.2;
        expect(std::fabs(tone_level(samples, 48000, frequency) - expected) < 0.005,
               "EQ shelf/bell gain agrees with requested dB");
    }

    const FilterSpec comp{FilterKind::compressor, -20.0F, true, {4.0F, 5.0F, 80.0F, 6.0F}};
    FilterChain compressor(48000, 2, {comp});
    std::vector<float> peaks(48000, 0.5F);
    for (std::size_t i = 1; i < peaks.size(); i += 2) peaks[i] = 0.05F;
    compressor.process(peaks.data(), peaks.size() / 2);
    const auto expected = 0.1 * std::pow(5.0, 0.25) * std::pow(10.0, 6.0 / 20.0);
    expect(std::fabs(peaks[peaks.size() - 2] - expected) < 0.001 &&
           std::fabs(peaks.back() * 10.0 - peaks[peaks.size() - 2]) < 0.001 &&
           peaks.front() > peaks[peaks.size() - 2],
           "Compressor applies attack, ratio and makeup gain with linked stereo");
    std::fill(peaks.begin(), peaks.end(), 0.01F);
    compressor.process(peaks.data(), peaks.size() / 2);
    expect(peaks.back() > peaks.front() && peaks.back() > .019F, "Compressor releases gain on quiet input");
    expect(!valid_filter_spec(FilterSpec{FilterKind::compressor, -20.0F, true, {0, 5, 80, 0}}) &&
           !valid_filter_spec(FilterSpec{FilterKind::equalizer, 0.0F, true,
                                        {std::numeric_limits<float>::quiet_NaN()}}),
           "native rejects invalid secondary filter parameters");

    const auto check_bands = [](FilterKind kind, std::span<const double> frequencies) {
        for (auto rate : {48000U, 192000U}) {
            for (std::size_t band = 0; band < frequencies.size(); ++band) {
                const float gain = band % 2 == 0 ? 6.0F : -6.0F;
                FilterSpec spec{kind, 0.0F, true};
                if (band == 0) spec.parameter = gain;
                else spec.additional[band - 1] = gain;
                const bool shelf = band == 0 || band == frequencies.size() - 1;
                const auto frequency = frequencies[band];
                auto samples = tone(rate, frequency);
                FilterChain eq(rate, 1, {spec});
                eq.process(samples.data(), samples.size());
                const auto expected = .1 * std::pow(10.0, gain / (shelf ? 40.0 : 20.0));
                if (std::fabs(tone_level(samples, rate, frequency) - expected) >= .003)
                    return false;
            }
        }
        return true;
    };
    const std::array five_band{100.0, 300.0, 1000.0, 3000.0, 8000.0};
    const std::array seven_band{80.0, 160.0, 400.0, 1000.0, 2500.0, 5000.0, 10000.0};
    expect(check_bands(FilterKind::equalizer_5_band, five_band),
           "all five EQ bands achieve the requested response at 48 and 192 kHz");
    expect(check_bands(FilterKind::equalizer_7_band, seven_band),
           "all seven EQ bands achieve the requested response at 48 and 192 kHz");
    FilterChain narrowband(8000, 1, {{FilterKind::equalizer_7_band, 0.0F, true,
                                    {0, 0, 0, 0, 12, -12}}});
    auto narrow_tone = tone(8000, 1000.0);
    const auto unchanged = narrow_tone;
    narrowband.process(narrow_tone.data(), narrow_tone.size());
    expect(narrow_tone == unchanged, "unavailable bands at low sample rates are bypassed");
    expect(!valid_filter_spec({FilterKind::equalizer_7_band, 0.0F, true, {0, 0, 0, 0, 0, 13}}),
           "native EQ rejects an invalid seventh band gain");
}

// Opt-in signal check for a reverb VST2 effect installed on this machine.
// Uses synthetic PCM without starting any Windows audio devices.
static void check_vst2_reverb(const wchar_t* path) {
    const auto file = std::wstring_view(path);
    const bool vst3 = file.ends_with(L".vst3");
    VstPluginHandle effect = vst3 ? load_vst3(path, 48000) : Vst2Plugin::load(path, 48000);
    const FilterSpec spec{FilterKind::vst2, 0.0F, true, {}, effect};
    for (const auto rate : {48000U, 192000U}) {
        effect->configure(static_cast<int>(rate));
        FilterChain chain(rate, 2, {spec});
        const auto packet = rate / 100;
        std::vector<float> pcm(packet * 2);
        double tail_energy = 0.0;
        double worst_ms = 0.0;
        for (unsigned block = 0; block < 180; ++block) {
            for (unsigned frame = 0; frame < packet; ++frame) {
                const auto angle = 2.0 * std::numbers::pi * 440.0 * (block * packet + frame) / rate;
                const float sample = block < 18 ? .25F * static_cast<float>(std::sin(angle)) : 0.0F;
                pcm[frame * 2] = sample;
                pcm[frame * 2 + 1] = sample * .6F;
            }
            const auto begin = std::chrono::steady_clock::now();
            chain.process(pcm.data(), packet);
            const auto elapsed = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - begin).count();
            if (block > 8) worst_ms = std::max(worst_ms, elapsed);
            for (const float sample : pcm) {
                if (!std::isfinite(sample)) throw std::runtime_error("Non-finite plugin output");
                if (block >= 23) tail_energy += static_cast<double>(sample) * sample;
            }
        }
        std::cout << (vst3 ? "VST3 " : "VST2 ") << rate << " Hz: tail energy " << tail_energy
                  << ", maximum time per 10 ms packet " << worst_ms << " ms\n";
        expect(tail_energy > .00001, "VST2 produces a reverb tail after the source is silent");
    }

    FilterChain retired(192000, 2, {spec});
    effect->close();
    std::array<float, 2> clean{.13F, -.27F};
    retired.process(clean.data(), 1);
    expect(clean[0] == .13F && clean[1] == -.27F, "retired VST graph snapshots bypass closed effects");
}

static void check_stereo_swap() {
    const FilterSpec stereo_swap{FilterKind::stereo_swap, 0.5F, true, {2.0F, 1.0F}};
    expect(valid_filter_spec(stereo_swap) &&
           !valid_filter_spec({FilterKind::stereo_swap, -0.01F, true, {1.0F}}) &&
           !valid_filter_spec({FilterKind::stereo_swap, 1.0F, true, {2.01F}}) &&
           !valid_filter_spec({FilterKind::stereo_swap, 1.0F, true, {1.0F, 2.0F}}),
           "Stereo Swap validates both output gains and the gain mode");

    FilterChain swap_first(48000, 2, {stereo_swap});
    FilterChain swap_second(48000, 2, {{FilterKind::stereo_swap, 0.0F, true, {1.5F, 0.0F}}});
    const std::array<float, 4> stereo{0.25F, 0.0F, 0.0F, -0.5F};
    auto first = stereo;
    auto second = stereo;
    swap_first.process(first.data(), first.size() / 2);
    swap_second.process(second.data(), second.size() / 2);
    expect(first == std::array{0.0F, 0.5F, -0.25F, 0.0F} &&
           second == std::array{0.0F, 0.25F, -0.5F, 0.0F},
           "Stereo Swap applies gains after swapping only in the graph with gain adjustment enabled");

    FilterChain swap_disabled(48000, 2, {{FilterKind::stereo_swap, 0.0F, false, {0.0F}}});
    FilterChain swap_mono(48000, 1, {stereo_swap});
    auto disabled = stereo;
    auto mono = stereo;
    swap_disabled.process(disabled.data(), disabled.size() / 2);
    swap_mono.process(mono.data(), mono.size());
    expect(disabled == stereo && mono == stereo, "Stereo Swap bypasses mono and disabled stages");
}

int wmain(int argc, wchar_t* argv[]) {
    try {
        if (argc == 3 && std::wstring_view(argv[1]) == L"--vst-reverb") {
            check_vst2_reverb(argv[2]);
            return 0;
        }
        RouteGraph graph;
        expect(graph.add_output(Output{1, L"Speakers", 1.0F, false}), "add physical output");
        expect(!graph.add_output(Output{2, L"Speakers", 1.0F, false}), "reject duplicate output");
        expect(graph.add_output(Output{3, L"Headphones", 1.0F, true}), "add second output");
        expect(graph.remove_output(1) && !graph.has_output(L"Speakers"), "removed output available");
        expect(graph.add_effect(Effect{100, EffectKind::gain, true, 0.5F}), "add Gain instance 1");
        expect(graph.add_effect(Effect{101, EffectKind::gain, true, 0.5F}), "add Gain instance 2");
        expect(!graph.add_effect(Effect{101, EffectKind::gain, true, 0.5F}), "reject duplicate effect ID");
        std::array<float, 4> samples{1.0F, -1.0F, 0.25F, -0.25F};
        graph.process(samples.data(), 2, 2);
        expect(std::fabs(samples[0] - .25F) < .00001F, "repeated effects processed in order");
        expect(graph.move_effect(101, 0) && graph.effects().front().instance_id == 101,
               "reorder effect instances");
        expect(graph.remove_effect(100), "remove individual effect");

        expect(valid_filter_spec(FilterSpec{FilterKind::gain, 1.0F, true}),
               "valid native Gain filter");
        expect(!valid_filter_spec(FilterSpec{FilterKind::limiter, -30.0F, true}),
               "reject invalid limiter ceiling");
        FilterChain direct(48000, 2, {});
        std::array<float, 4> direct_pcm{0.3F, -0.4F, 0.8F, -0.9F};
        direct.process(direct_pcm.data(), 2);
        expect(direct.empty() && direct_pcm[0] == 0.3F && direct_pcm[3] == -0.9F,
               "zero filters preserves PCM unchanged");

        check_stereo_swap();

        FilterChain gain_twice(48000, 1, {
            {FilterKind::gain, 0.5F, true},
            {FilterKind::gain, 0.5F, true}
        });
        std::array<float, 2> twice{0.8F, -0.8F};
        gain_twice.process(twice.data(), twice.size());
        expect(std::fabs(twice[0] - 0.2F) < 0.0001F,
               "two independent Gain instances process sequentially");

        FilterChain limiter_gain(48000, 1, {
            {FilterKind::limiter, -6.0F, true},
            {FilterKind::gain, 0.5F, true}
        });
        FilterChain gain_limiter(48000, 1, {
            {FilterKind::gain, 0.5F, true},
            {FilterKind::limiter, -6.0F, true}
        });
        float a = 1.0F, b = 1.0F;
        limiter_gain.process(&a, 1);
        gain_limiter.process(&b, 1);
        expect(a < b - 0.1F, "real DSP filter order changes output");

        FilterChain gate(48000, 1, {{FilterKind::noise_gate, -45.0F, true}});
        std::vector<float> soft(4800, 0.00001F);
        gate.process(soft.data(), soft.size());
        expect(soft.back() < 0.000007F,
               "noise gate attenuates below-threshold signal");

        FilterChain repeated_noise(48000, 1, {
            {FilterKind::rnnoise, 0.0F, true},
            {FilterKind::rnnoise, 0.0F, true},
            {FilterKind::gain, 1.0F, true}
        });
        std::vector<float> noise_frame(480 * 2, 0.01F);
        repeated_noise.process(noise_frame.data(), 960);
        expect(repeated_noise.size() == 3 &&
               std::all_of(noise_frame.begin(), noise_frame.end(),
                   [](float f){ return std::isfinite(f) && std::fabs(f) <= 1.0F; }),
               "RNNoise may repeat as separately owned ordered filter instances");
        check_voice_filters();
        check_deepfilter();
        check_denoiser_channel_modes();
        check_deepfilter_low_delay();

        StreamResampler down(192000, 2, 48000, 2);
        std::vector<float> down_input(1920 * 2, .25F);
        down.push(down_input.data(), 1920);
        std::vector<float> down_output(480 * 2, 0);
        expect(down.pop(down_output.data(), 480) == 480, "resample 192k to 48k frame count");
        expect(std::fabs(down_output[0] - .25F) < .00001F &&
               down.overrun_frames() == 0, "downsample passes steady signal");

        StreamResampler up(48000, 1, 192000, 2);
        std::vector<float> up_input(480, 0.5F);
        up.push(up_input.data(), 480);
        std::vector<float> up_output(1916 * 2);
        expect(up.pop(up_output.data(), 1916) == 1916, "resample 48k to 192k frame count");
        expect(std::fabs(up_output[0] - .5F) < .00001F &&
               std::fabs(up_output[1] - .5F) < .00001F,
               "mono input maps to stereo output");

        // Windowed-sinc resampling must reject out-of-band noise that would
        // fold into the 48-kHz RNNoise input under plain linear decimation.
        for (auto quality : {ResamplerQuality::balanced,
                             ResamplerQuality::high, ResamplerQuality::studio}) {
            auto measure = [&](double hz) {
                StreamResampler converter(192000, 1, 48000, 1, 100, quality);
                const auto pcm = tone(192000, hz);
                // Use 50ms rather than the full test-tone length to stay
                // inside the bounded 100-ms output queue.
                converter.push(pcm.data(), 192000 / 20);
                std::vector<float> out(48000 / 20);
                expect(converter.pop(out.data(), out.size()) == out.size(),
                       "FIR downsample emits the expected 48-kHz sample count");
                return tone_level(out, 48000, hz < 24000 ? hz : 48000 - hz);
            };
            const auto pass = measure(1000.0);
            const auto alias = measure(44000.0);
            expect(pass > .083 && pass < .115 && alias < 0.004,
                   "FIR conversion preserves 1-kHz speech and rejects 44-kHz aliases");
        }
        {
            StreamResampler converter(48000, 1, 192000, 1, 100,
                                      ResamplerQuality::high);
            const auto source = tone(48000, 10000.0);
            converter.push(source.data(), 48000 / 20);
            std::vector<float> rendered(192000 / 20);
            expect(converter.pop(rendered.data(), rendered.size()) == rendered.size(),
                   "FIR upsample emits the expected source-rate sample count");
            expect(tone_level(rendered, 192000, 10000.0) > .08 &&
                   tone_level(rendered, 192000, 38000.0) < .005,
                   "FIR upsampling suppresses spectral images");
        }
        {
            FilterSpec defaults{FilterKind::rnnoise, 0.0F, true};
            expect(valid_filter_spec(defaults), "RNNoise legacy ABI parameters remain valid");
            FilterSpec setting{FilterKind::rnnoise, 0.0F, true, {3.0F, 37.5F}};
            expect(valid_filter_spec(setting),
                   "RNNoise FIR mode and fractional high-band percentage use reserved parameters");
            setting.additional[0] = 3.5F;
            expect(!valid_filter_spec(setting),
                   "RNNoise rejects fractional or unsupported processing modes");
            setting.additional[0] = 0.0F;
            setting.additional[1] = 100.1F;
            expect(!valid_filter_spec(setting), "RNNoise rejects high-band levels above 100%");
            setting.additional[1] = -0.1F;
            expect(!valid_filter_spec(setting), "RNNoise rejects high-band levels below 0%");
            setting.additional[1] = 0.1F;
            expect(valid_filter_spec(setting), "RNNoise accepts fractional high-band mix 0.1%");
        }
        {
            // The high band is opt-in. A 34-kHz component is inaudible to the
            // 48-kHz RNNoise model but can be restored only for high-rate inputs.
            RnnoiseProcessor suppressed(192000, 1, {}, 0, 0);
            RnnoiseProcessor restored(192000, 1, {}, 0, 100.0F);
            RnnoiseProcessor restored_part(192000, 1, {}, 0, 37.5F);
            std::vector<float> wet(1920), mixed(1920), partial(1920);
            std::vector<float> wet_last, mixed_last, partial_last;
            for (std::size_t block = 0; block < 32; ++block) {
                for (std::size_t i = 0; i < wet.size(); ++i) {
                    const auto position = block * wet.size() + i;
                    const float value = 0.10F * static_cast<float>(
                        std::sin(2.0 * std::numbers::pi * 34000.0 * position / 192000.0));
                    wet[i] = value;
                    mixed[i] = value;
                    partial[i] = value;
                }
                suppressed.process(wet.data(), wet.size());
                restored.process(mixed.data(), mixed.size());
                restored_part.process(partial.data(), partial.size());
                if (block > 15) {
                    wet_last.insert(wet_last.end(), wet.begin(), wet.end());
                    mixed_last.insert(mixed_last.end(), mixed.begin(), mixed.end());
                    partial_last.insert(partial_last.end(), partial.begin(), partial.end());
                }
            }
            const auto wet_level = tone_level(wet_last, 192000, 34000.0);
            const auto mixed_level = tone_level(mixed_last, 192000, 34000.0);
            const auto partial_level = tone_level(partial_last, 192000, 34000.0);
            expect(wet_level < 0.005 && mixed_level > 0.055,
                   "0% high-band mix removes dry high-band completely; 100% restores it");
            expect(partial_level > 0.016 && partial_level < 0.053,
                   "Fractional 37.5% high-band mix produces proportional output");
        }

        {
            // Polyphase state must be identical for packets of different sizes.
            // The route may deliver 5/10-ms or irregular WASAPI periods.
            StreamResampler whole(192000, 2, 48000, 2, 100, ResamplerQuality::high);
            StreamResampler split(192000, 2, 48000, 2, 100, ResamplerQuality::high);
            std::vector<float> source(1920 * 2);
            for (std::size_t i = 0; i < 1920; ++i) {
                source[i * 2] = static_cast<float>(
                    .16 * std::sin(2.0 * std::numbers::pi * 3100.0 * i / 192000.0));
                source[i * 2 + 1] = static_cast<float>(
                    .11 * std::sin(2.0 * std::numbers::pi * 5100.0 * i / 192000.0));
            }
            whole.push(source.data(), 1920);
            for (std::size_t offset = 0; offset < 1920; offset += 240)
                split.push(source.data() + offset * 2, 240);
            std::vector<float> same(480 * 2), fragmented(480 * 2);
            const auto whole_count = whole.pop(same.data(), 480);
            const auto split_count = split.pop(fragmented.data(), 480);
            float max_error = 0.0F;
            for (std::size_t i = 0; i < same.size(); ++i)
                max_error = std::max(max_error, std::fabs(same[i] - fragmented[i]));
            expect(whole_count == 480 && split_count == 480 && max_error < .00002F,
                   "Stereo FIR resampling is independent of WASAPI packet boundaries");
        }
        {
            // At a native 48-kHz rate no above-Nyquist band is available to
            // restore; selecting high-band mix must not alter output.
            RnnoiseProcessor off(48000, 1, {}, 0, 0);
            RnnoiseProcessor on(48000, 1, {}, 0, 100.0F);
            std::vector<float> first(480), second(480);
            bool identical = true;
            for (std::size_t block = 0; block < 8; ++block) {
                for (std::size_t i = 0; i < first.size(); ++i)
                    first[i] = second[i] = static_cast<float>(
                        .1 * std::sin(2.0 * std::numbers::pi * 3000.0 *
                                      (block * 480 + i) / 48000.0));
                off.process(first.data(), first.size());
                on.process(second.data(), second.size());
                identical = identical && first == second;
            }
            expect(identical, "High-band mix has no effect at a 48-kHz input rate");
        }
        StreamResampler matching(8000, 1, 8000, 1, 20);
        std::vector<float> spread(170);
        for (std::size_t i = 0; i < spread.size(); ++i)
            spread[i] = static_cast<float>(i) / 100.0F - 1.1F;
        matching.push(spread.data(), 150);
        std::vector<float> first(130);
        expect(matching.pop(first.data(), 130) == 130 && first.front() == -1.0F,
               "matching PCM sends every frame immediately with clipping");
        matching.push(spread.data() + 150, 20);
        std::vector<float> second(42);
        expect(matching.pop(second.data(), 42) == 40 &&
               std::equal(second.begin(), second.begin() + 40, spread.begin() + 130) &&
               second[40] == 0.0F && second[41] == 0.0F,
               "matching PCM preserves frame order through ring wrap and zero-fills underrun");

        StreamResampler bounded(48000, 2, 48000, 2, 20);
        std::vector<float> flood(4800 * 2, .2F);
        bounded.push(flood.data(), 4800);
        expect(bounded.overrun_frames() == 3840 && bounded.buffered_frames() == 960,
               "resampler ring is bounded and reports overrun");
        std::vector<float> large_read(2000 * 2);
        bounded.pop(large_read.data(), 2000);
        expect(bounded.underrun_frames() > 0, "resampler reports underrun");

        // RNNoise 48-kHz/480-sample standard model in a streaming DSP wrapper:
        // tests exercise internal states without opening any audio devices.
        for (auto rate : {44100U, 48000U, 96000U, 192000U}) {
            for (std::uint16_t channels : {std::uint16_t{1}, std::uint16_t{2}}) {
                RnnoiseProcessor noise(rate, channels);
                const auto frames_per_call = static_cast<std::size_t>(rate / 100);
                std::vector<float> block(frames_per_call * channels, 0.0F);
                for (int iteration = 0; iteration < 20; ++iteration) {
                    for (std::size_t i = 0; i < block.size(); ++i)
                        block[i] = 0.1F * std::sin(static_cast<float>(i + iteration * block.size()) * .15F);
                    noise.process(block.data(), frames_per_call);
                    for (float sample : block)
                        if (!std::isfinite(sample) || std::fabs(sample) > 1.0001F)
                            throw std::runtime_error("RNNoise returned non-finite or out-of-range PCM");
                }
                expect(noise.processed_frames() == 20 * frames_per_call,
                       "RNNoise streaming finite PCM across mono/stereo sample rates");
                noise.reset();
                expect(noise.processed_frames() == 0,
                       "RNNoise processor state resets safely");
            }
        }
        // Check each independently bundled RNNoise module with real inference,
        // not merely a filename/format test. No Windows audio device needed.
        const auto module_root = std::filesystem::absolute(
            std::filesystem::path{L"../../assets/rnnoise-modules"});
        for (const auto* module : {L"general-signal", L"general-voice",
                                   L"recording-signal", L"recording-voice",
                                   L"recording-speech"}) {
            const auto path = module_root / module / L"model.rnnn";
            expect(RnnoiseProcessor::validate_model_file(path.wstring()),
                   "bundled RNNoise model passes native compatibility and inference");
            FilterSpec module_spec{FilterKind::rnnoise, 0.0F, true};
            module_spec.rnnoise_model_path = path.wstring();
            FilterChain module_chain(48000, 2, {module_spec});
            std::array<float, 960> model_test_samples{};
            for (std::size_t i = 0; i < model_test_samples.size(); ++i)
                model_test_samples[i] = 0.12F * std::sin(static_cast<float>(i) * 0.06F);
            module_chain.process(model_test_samples.data(), 480);
            expect(std::all_of(model_test_samples.begin(), model_test_samples.end(),
                               [](float value) {
                                   return std::isfinite(value) && std::fabs(value) <= 1.0001F;
                               }),
                   "external RNNoise model produces finite stereo output");
        }
        if (argc > 1 && std::wstring_view(argv[1]) == L"--devices") {
            auto capture = enumerate_endpoints(true);
            auto render = enumerate_endpoints(false);
            std::wcout << L"Native capture endpoints: " << capture.size() << L"\n";
            for (const auto& endpoint : capture)
                std::wcout << L"  " << endpoint.name <<
                    (endpoint.is_default ? L" [default]" : L"") << L"\n";
            std::wcout << L"Native render endpoints: " << render.size() << L"\n";
            for (const auto& endpoint : render)
                std::wcout << L"  " << endpoint.name <<
                    (endpoint.is_default ? L" [default]" : L"") << L"\n";
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << "\n";
        return 1;
    }
}
