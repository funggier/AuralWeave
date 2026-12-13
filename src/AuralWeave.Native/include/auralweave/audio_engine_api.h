#pragma once
#include <cstdint>
#include <cstddef>

#if defined(_WIN32)
#define AW_API extern "C" __declspec(dllexport)
#else
#define AW_API extern "C"
#endif

// Stable C ABI for an isolated native WASAPI streaming prototype.
// Result 0 = failure, 1 = success. Caller owns aw_create/aw_destroy lifetime.
// Source: "capture:<MMDevice ID>", "loopback:<MMDevice ID>",
// or "application:<PID>:<creation FILETIME>".
// Render devices: raw Windows IMMDevice endpoint IDs.
AW_API void* aw_create() noexcept;
AW_API void aw_destroy(void* handle) noexcept;
AW_API int aw_start(void* handle, const wchar_t* source_id,
                    const wchar_t* const* endpoint_ids,
                    const float* gains, const int* muted, int output_count) noexcept;
AW_API void aw_stop(void* handle) noexcept;
AW_API int aw_state(void* handle) noexcept; // 0 stopped,1 starting,2 running,3 error
AW_API std::uint64_t aw_captured_frames(void* handle) noexcept;
AW_API std::uint64_t aw_dropped_render_frames(void* handle) noexcept;
AW_API std::uint64_t aw_underrun_render_frames(void* handle) noexcept;
AW_API float aw_input_peak(void* handle) noexcept;
AW_API int aw_input_sample_rate(void* handle) noexcept;
// Ordered native filter chain. Empty chain is a DSP bypass.
// Original layout: Gain=1, RNNoise=2, Gate=3, Limiter=4, one float per stage.
// RNNoise keeps parameter=0; v5 adds per-filter external model paths.
AW_API int aw_set_filter_chain(void* handle, const int* kinds, const float* parameters,
                               const int* enabled, int count) noexcept;
// v2 layout: five consecutive floats per stage, unused fields zero.
// Equalizer=5: low/mid/high gain (dB). Compressor=6: threshold (dBFS),
// ratio, attack (ms), release (ms), makeup gain (dB).
// Kind 7 is reserved. All scalar effects use the first float.
AW_API int aw_set_filter_chain_v2(void* handle, const int* kinds, const float* parameters,
                                  const int* enabled, int count) noexcept;
// v3 layout: seven consecutive floats per stage. Extends v2 with
// EQ (5 Band)=8 and EQ (7 Band)=9, both packed lowest to highest frequency.
// Existing kinds use the same leading values as before. Unused fields are zero.
AW_API int aw_set_filter_chain_v3(void* handle, const int* kinds, const float* parameters,
                                  const int* enabled, int count) noexcept;
// v4 keeps the v3 layout, with one extra handle per stage. Kind 10
// accepts handles from either VST loader. Non-VST entries have null handles.
AW_API int aw_set_filter_chain_v4(void* handle, const int* kinds, const float* parameters,
                                  const int* enabled, void* const* plugins, int count) noexcept;

// v5 appends one optional absolute RNNoise model path per filter; nullptr
// selects built-in Standard. Model files must be compatible with RNNoise v0.1.1.
// RNNoise and DeepFilterNet3 share these extras in the seven-float stage layout:
//   offset+1 = resampling quality (0 High FIR default, 1 legacy linear,
//                                2 Balanced FIR, 3 Maximum FIR)
//   offset+2 = continuous dry high-band mix percent (0 Off, 0..100%)
//   offset+3 = channel mode (0 preserve channels, 1 average L/R and duplicate mono output)
// DeepFilterNet3 (kind 11) uses offset+0 for attenuation limit in dB (0 bypass).
// DeepFilterNet3 uses offset+4 for model (0 standard, 1 Low Latency).
// Stereo Swap (kind 12): offset+0 = left output gain, offset+1 = right output gain (0..2).
// offset+2 = apply gains after the swap (0 unity gain, 1 use the gains above).
// A mono input passes through unchanged.
AW_API int aw_set_filter_chain_v5(void* handle, const int* kinds, const float* parameters,
                                  const int* enabled, void* const* plugins,
                                  const wchar_t* const* rnnoise_paths, int count) noexcept;
AW_API int aw_rnnoise_model_validate(const wchar_t* path) noexcept;

AW_API void* aw_vst2_load(const wchar_t* path, int sample_rate, wchar_t* error, std::size_t size) noexcept;
AW_API void* aw_vst3_load(const wchar_t* path, int sample_rate, wchar_t* error, std::size_t size) noexcept;
// These lifecycle functions also accept VST3 handles.
AW_API void aw_vst2_close(void* handle) noexcept;
AW_API int aw_vst2_configure(void* handle, int sample_rate, wchar_t* error, std::size_t size) noexcept;
AW_API int aw_vst2_has_editor(void* handle) noexcept;
AW_API int aw_vst2_show_editor(void* handle, void* owner, wchar_t* error, std::size_t size) noexcept;
// Editor UI thread only. Colors use Win32 COLORREF byte order (0x00BBGGRR).
AW_API void aw_vst_set_editor_palette(std::uint32_t background, std::uint32_t text, std::uint32_t border,
                                      std::uint32_t hover, std::uint32_t pressed) noexcept;
// 0 = DSP bypass; 1 = built-in RNNoise v0.1.1 standard model.
AW_API int aw_set_noise_mode(void* handle, int mode) noexcept;
AW_API int aw_set_effects(void* handle, const float* gains, const int* enabled, int count) noexcept;
AW_API int aw_set_output(void* handle, int index, float gain, int muted) noexcept;
AW_API void aw_last_error(void* handle, wchar_t* buffer, std::size_t capacity) noexcept;

// Native Windows Core Audio endpoints (kind 0=capture, 1=render).
// Query names/IDs, default endpoint and supported shared mix rate/channels.
AW_API int aw_endpoint_count(int kind) noexcept;
// Returns the available process count and writes up to capacity playback-session PIDs.
AW_API int aw_audio_session_processes(int* ids, int capacity) noexcept;
AW_API int aw_endpoint_get(int kind, int index,
                           wchar_t* id, std::size_t id_capacity,
                           wchar_t* name, std::size_t name_capacity,
                           int* is_default, int* sample_rate,
                           int* channels) noexcept;
