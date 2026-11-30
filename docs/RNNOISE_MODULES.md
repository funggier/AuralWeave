# RNNoise modular models — AuralWeave

## Design

The embedded Xiph RNNoise v0.1.1 **Standard** model remains the default for every new RNNoise filter and all old presets. Nothing is downloaded at runtime.

Additional model modules are installed beneath the **portable program folder**:

```text
AuralWeave.exe
AuralWeave.Native.dll
models/
  rnnoise/
    general-signal/
      model.json
      model.rnnn
    recording-voice/
      model.json
      model.rnnn
    <custom-module-id>/
      model.json
      model.rnnn
```

Module identity is the folder name (lowercase ASCII letters/numbers, underscores and hyphens). The separate `model.json` stores `SchemaVersion`, `Id`, `Name`, `Description`, `Source`, and `License`. `Id` must exactly match the folder name. The same ID is preserved when the portable folder is moved to another computer.

The installed list is discovered dynamically; there are **no hardcoded model-name or file-path mappings in the native engine**. RNNoise card controls:
- Model dropdown (per filter; Standard first), plus **Add model...**, **Refresh**, **Remove model**
- Add checks the external file with the actual native runtime before copying into a new module folder
- Remove deletes the selected installed module folder, but not built-in Standard
- Active routes using the selected module prevent removal until the filter is switched off or the route stops

Old `.awfilter` presets use Standard (no new model field). Version 7 adds an optional `RnnoiseModelId` on RNNoise stages; the order of items in the dropdown does not affect restored IDs. Missing modules are **shown as missing** rather than silently substituting Standard.

The native API adds `aw_set_filter_chain_v5` with an optional model path for each filter, retaining the older v1-v4 C ABI exports. Model loading and graph preparation are performed outside the audio callback; processing uses per-channel RNNoise state. Invalid/incompatible modules are rejected.

## Included models

The pinned additional models are from [GregorR/rnnoise-models](https://github.com/GregorR/rnnoise-models) (master commit `3eee541a283fd3b8f81b85b1748e3b9ccbefa04d`). The upstream author states that the generated model weights themselves are not subject to copyright. All five have the `rnnoise-nu model file version 1` format and have been tested against the bundled Xiph v0.1.1 runtime.

| Module ID | Source file | Expected noise | Expected signal |
| --- | --- | --- | --- |
| `general-signal` | `mp.rnnn` | General | General |
| `general-voice` | `lq.rnnn` | General | Voice incl. laughter |
| `recording-signal` | `cb.rnnn` | Recording | General |
| `recording-voice` | `bd.rnnn` | Recording | Voice incl. laughter |
| `recording-speech` | `sh.rnnn` | Recording | Speech |

These are different **training targets**, **not validated Small/Medium/Large compute-size tiers**. Never label them as different network capacities. Native RNNoise v0.1.1 accepts the 42-input/22-output, compatible `.rnnn` format. Models of incompatible architecture, future formats, or arbitrary runtime binaries require a separate loader/processing adapter; the module folder alone cannot make incompatible networks work.

Bundled source assets are in `assets/rnnoise-modules/`; `scripts/build-windows.ps1` installs them into the output folder and portable publish. The application can run without any additional module files, selecting Standard.

## Adding a new module

Use **RNNoise → Add model...** and select a compatible `.rnnn` file. The app validates it, copies it to a new module folder and selects it for the active filter slot. Alternatively install a complete module folder containing `model.rnnn` and matching `model.json` and click **Refresh**. No rebuild or network connection is needed.

Before distributing new third-party model files, check each source's actual license and provenance. A user-installed model does not imply AuralWeave obtained distribution rights.

## Verification

- Native smoke: standard RNNoise plus all five external modules, 48-kHz stereo finite output.
- Managed tests: registry install/discover/remove, invalid model rejection, preset v7 round-trip, schemas 1-6 unchanged.
- Further hardware QA: subjective voice quality, A/B listening, 192-kHz capture/stream switching, CPU and latency measurement.
