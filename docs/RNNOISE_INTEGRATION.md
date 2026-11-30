# RNNoise — native audio pipeline and resampling modes

## Source and license

- Xiph.Org RNNoise v0.1.1, pinned commit `6cbfd53eb348a8d394e0757b4025c6ded34eb2b6`
- Source: `third_party/rnnoise`, license: BSD-3-Clause, original `COPYING` included
- Standard weights embedded in the native DLL; five additional compatible RNNoise-nu modules are in `models/rnnoise`.
- RNNoise inference itself **always** runs at 48,000 samples per second, in 480-sample / 10-ms frames. A device set to 96 or 192 kHz does not raise the neural model's inference rate.

## Pipeline

```text
WASAPI capture (native device rate, mono/stereo)
  -> Ordered effect chain
       RNNoise disabled: original PCM bypassed unchanged
       RNNoise enabled:
            +-> input SRC: device rate -> 48 kHz (selectable quality)
            |   -> RNNoise fixed 480-sample inference
            |   -> output SRC: 48 kHz -> original device rate
            |       -> wet denoised signal -----------------+
            |                                               +-> final mixed PCM
            +-> [only if High-band mix enabled and >48 kHz]
                dry original, high-pass ~24 kHz,
                delay-compensated and gain-scaled -----------+
  -> Other native effect stages
  -> Independent output converters (original output-routing behavior)
  -> WASAPI playback endpoints
```

The high-band mixing path is **optional and disabled by default**. Restoring dry high-frequency content also restores dry high-frequency noise. It is **not** another RNNoise denoiser, and does not improve model inference itself. When the capture rate is at or below 48 kHz no separate >24-kHz band exists; choosing a high-band option does not add it.

## Per-RNNoise filter controls: resampling dropdown and high-band slider

**Resampling quality** (applies to both RNNoise rate conversions):
- **Fast / Legacy (Linear):** previous low-CPU linear interpolation, no proper anti-alias filter. Useful for comparison only; not recommended when downsampling 96/192 kHz.
- **Balanced:** Blackman-windowed polyphase sinc FIR, nominal 32 output-rate taps (tap count scales with downsampling ratio).
- **High Quality (default):** 64 output-rate taps, anti-alias lowpass passband to about 92% of the limiting Nyquist.
- **Maximum Quality:** 96 output-rate taps, increased CPU and FIR group delay.

The polyphase coefficients are precomputed and stored when constructing a filter chain, outside the audio callback. Memory is bounded; no FIR coefficient generation or heap allocations take place in `process()`. The output-routing resamplers remain unchanged (legacy linear) because the resampling dropdown affects **only RNNoise's two internal SRC stages**.

**High-band mix slider** (original dry content, applied only for device rates above 48 kHz):
- Range: **0–100% in 0.1% increments**. The UI displays the actual percentage, not a discrete preset.
- **0% (default) means Off:** RNNoise-processed output only. The optional dry high-band DSP path is not created. This does not mean the model eliminates 100% of noise.
- **Any nonzero percentage:** mix exactly that gain fraction of the original high-pass-filtered dry signal above approximately 24 kHz, delayed to approximate the RNNoise wet processing latency and FIR group delay. Example: 37.5% means a dry-high-band gain coefficient of 0.375.

These are implementation gain percentages, **not percentages of noise eliminated or signal quality**. The high-pass crossover is a real finite-length FIR transition (not an ideal brick wall); some neighboring audible frequencies and noise may leak into the mix. High-band mixing is unsuitable for applications where strict suppression of all background noise is required.

## Processing and backward compatibility

- RNNoise stage quality and continuous high-band percentage (0..100) use the first two formerly-unused parameter lanes of the `aw_set_filter_chain_v5` seven-float ABI, leaving model paths, all older entry points, and other filter types unchanged.
- Old native callers pass zero for both: `quality=0` means new High Quality FIR, `high_band_percent=0.0` means Off.
- User filter presets with default settings keep their existing schema (v2 or v7, as applicable). Preset **schema 8** only appears when a nondefault resampling mode or high-band mix mode is chosen. Old presets continue loading.
- Source rate and channels are obtained from the actual WASAPI endpoint at graph initialization. Processing states reset on re-enable or graph changes.
- Causal FIR adds small, sample-rate-dependent group delay. The existing RNNoise 480-sample frame adapter also buffers audio; 10 ms is the RNNoise frame size, **not** an end-to-end latency guarantee.
- No additional FIR processing is needed when the device rate is exactly 48 kHz and channel counts match.

## Verification and limitations

- Native C++ tests verify passband, anti-alias attenuation of a 44-kHz input when downsampling 192 to 48 kHz, upsampling images, high-band Off versus Full behavior, and compatibility of the five model modules.
- Managed regression tests check enum values, preset schema 8 round-trip, and rejection of unsupported configurations.
- Higher-quality FIR is CPU-intensive at high device rates and in stacks of multiple RNNoise filters. Choose Balanced or Fast if required by CPU constraints, and use actual output monitoring.
- Listening tests for noise suppression, phase/crossover behavior, true hardware latency and per-device CPU utilization are still required before making subjective quality or low-latency claims.
- This is not a change to the RNNoise model architecture or training data.
