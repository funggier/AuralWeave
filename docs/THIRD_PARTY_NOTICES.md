# Third-party Components and Licensing

AuralWeave original source: MIT License, Copyright (c) 2026 funggier.
See the repository root `LICENSE`.

## Included in the Windows Portable package

**RNNoise** — Xiph.Org, pinned upstream `v0.1.1`,
commit `6cbfd53eb348a8d394e0757b4025c6ded34eb2b6`.

- Purpose: optional neural noise reduction
- Distribution: source under `third_party/rnnoise`; embedded Standard
  weights from `src/rnn_data.c`, compiled into `AuralWeave.Native.dll`
- License: BSD 3-Clause. Full original notice: `third_party/rnnoise/COPYING`,
  copied in Windows ZIP as `licenses/RNNoise-v0.1.1-BSD-3-Clause.txt`
- Modifications: MSVC compatibility changes to two C files; see vendor README
- No RNNoise model downloads are performed when running or building.
- Five optional RNNoise-nu compatible model weights from
  https://github.com/GregorR/rnnoise-models (commit
  `3eee541a283fd3b8f81b85b1748e3b9ccbefa04d`) are included in
  `assets/rnnoise-modules` and copied to portable `models/rnnoise`.
  The source author states these generated weights are not subject to copyright.
  See `docs/RNNOISE_MODULES.md` for names, provenance and format limits.

**DeepFilterNet3** — Hendrik Schröter and contributors. AuralWeave pins the upstream Rust runtime and full-band model weights at commit `7b14b895fe7fc42cab72b4a4c1e49c982bd6404b`. The upstream code and pretrained weights are available under MIT or Apache-2.0. The standard model is embedded in `auralweave_deepfilter.dll` and the official Low Latency model ships in `models/deepfilter/DeepFilterNet3_ll_onnx.tar.gz`. Upstream and Cargo dependency notices are in `licenses/deepfilter-licenses`. [Upstream source and license](https://github.com/Rikorose/DeepFilterNet/tree/7b14b895fe7fc42cab72b4a4c1e49c982bd6404b)

**RustAudio/vst-rs** — MIT-licensed reference for the VST2 ABI layout and operation numbers used by AuralWeave's C++ host. Reference commit `ab74a5682df4fc08e1f78a28fac12aad1ff5fe0b`. The original license is stored in `third_party/vst-rs/LICENSE` and included in the Portable ZIP as `licenses/vst-rs-MIT.txt`. [Upstream project](https://github.com/RustAudio/vst-rs/tree/ab74a5682df4fc08e1f78a28fac12aad1ff5fe0b)

**Steinberg VST3 Plug-In Interfaces** — MIT. Selected unmodified headers from tag `v3.8.0_build_66`, commit `31d6eeba6daaa3e2a8bfbe3e7a90ca0b7fbfbc1c` are in `third_party/vst3/pluginterfaces`. License: `third_party/vst3/LICENSE.txt`, copied to `licenses/Steinberg-VST3-MIT.txt` in the Windows ZIP. [Upstream project](https://github.com/steinbergmedia/vst3_pluginterfaces/tree/v3.8.0_build_66)

Installed third-party effects, including BABY Audio Crystalline, are supplied by their publishers.

**Windows Core Audio, .NET 8/WPF** — Microsoft platform/runtime components;
relevant redistribution conditions must be observed.

## Optional external audio routing

VB-CABLE is distributed by VB-Audio under its own license and installed separately. The AuralWeave package links to the publisher and includes the VB-CABLE routing guide in `RELEASE_NOTES.md`.

The project's MIT License applies to original AuralWeave source.
