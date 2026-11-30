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

Module identity is the folder name (lowercase ASCII letters/numbers, underscores and hyphens). The separate `model.json` stores the module's exact identity and provenance. Schema 2 has `Publisher`, `ModelName`, optional `ModelVersion`, `TrainingSuite`, `OriginalFileName`, `SourceRevision`, `ModelFormatVersion`, `Sha256`, alongside the legacy `Id`, `Name`, `Description`, `Source`, and `License`. Schema 1 remains readable. `Id` must match its installed folder and is stable when moved to another computer or referenced by a preset. New imports use a content-hash-qualified ID; updating weights never silently replaces an older revision.

### Identity fields (never conflate these)

- `Name` / `TrainingSuite`: the developer's exact suite identifier (for the bundled 2018 models, includes the suite date)
- `ModelName`: exact model name from the developer, without AuralWeave's descriptive aliases
- `ModelVersion`: **only** the upstream's explicit model release/version, or `null` when none is published
- `SourceRevision`: upstream Git repository commit / revision identifying where the bytes were obtained; **not a model version**
- `ModelFormatVersion`: model file interchange format (currently RNNoise-nu v1); **not a model version**
- `Sha256`: full SHA-256 of the actual `model.rnnn` bytes; protects against silently substituting different weights
- `Id`: stable AuralWeave installation and preset reference; the five original category IDs are retained solely for compatibility

New files with identical filenames but different content acquire different IDs. For a self-describing package, a conflicting old ID is automatically extended with the weight fingerprint. A stale preset never silently selects another revision.

The installed list is discovered dynamically; there are **no hardcoded model-name or file-path mappings in the native engine**. RNNoise card controls:
- Model dropdown (per filter; Standard first), plus **Add model...**, **Refresh**, **Remove model**
- Add accepts standalone `.rnnn` weights (version and publisher shown as unknown) or a complete `model.json` + `model.rnnn` package (publisher, model name and version read from its manifest); validates the native file format before copying into a new module folder
- Remove deletes the selected installed module folder, but not built-in Standard
- Active routes using the selected module prevent removal until the filter is switched off or the route stops

Old `.awfilter` presets use Standard (no new model field). Version 7 adds an optional `RnnoiseModelId` on RNNoise stages; the order of items in the dropdown does not affect restored IDs. Missing modules are **shown as missing** rather than silently substituting Standard.

The native API adds `aw_set_filter_chain_v5` with an optional model path for each filter, retaining the older v1-v4 C ABI exports. Model loading and graph preparation are performed outside the audio callback; processing uses per-channel RNNoise state. Invalid/incompatible modules are rejected.

## Included models

The pinned additional models are from [GregorR/rnnoise-models](https://github.com/GregorR/rnnoise-models) (repository snapshot commit `3eee541a283fd3b8f81b85b1748e3b9ccbefa04d`). The upstream author states that the generated weights themselves are not subject to copyright. Each original model directory has an authoritative `info.txt` with a `SUITE` identifier and an `INTENT` statement. The upstream does **not** supply standalone semantic release versions for these five models. Dates are part of the developer's training-suite names, **not invented release versions**.

`rnnoise-nu model file version 1` refers to the file format; Xiph RNNoise `v0.1.1` is the embedded processing engine version; Git commit `3eee541a` identifies the repository snapshot. These are three separate identifiers. SHA-256 pins the exact weights so a changed version cannot silently masquerade as the original. All five have been tested against the bundled Xiph v0.1.1 runtime.

| Developer's exact training suite (shown in dropdown) | Original file | Intent (from upstream info.txt) | Installed ID (legacy presets remain valid) |
| --- | --- | --- | --- |
| `marathon-prescription-2018-08-29` | `mp.rnnn` | General use in a noisy recording environment | `general-signal` |
| `leavened-quisling-2018-08-31` | `lq.rnnn` | Voice in a noisy recording environment | `general-voice` |
| `conjoined-burgers-2018-08-28` | `cb.rnnn` | General use with normal recording noise such as fans/AC/PC | `recording-signal` |
| `beguiling-drafter-2018-08-30` | `bd.rnnn` | Voice with normal recording noise such as fans/AC/PC | `recording-voice` |
| `somnolent-hogwash-2018-09-01` | `sh.rnnn` | Speech only with normal recording noise; excludes coughing/laughter | `recording-speech` |

These are different **training targets**, **not validated Small/Medium/Large compute-size tiers**. Never label them as different network capacities. Native RNNoise v0.1.1 accepts the 42-input/22-output, compatible `.rnnn` format. Models of incompatible architecture, future formats, or arbitrary runtime binaries require a separate loader/processing adapter; the module folder alone cannot make incompatible networks work.

Bundled source assets are in `assets/rnnoise-modules/`; `scripts/build-windows.ps1` installs them into the output folder and portable publish. The application can run without any additional module files, selecting Standard.

## Adding a new module

Use **RNNoise → Add model...** to select a compatible `.rnnn` file. For metadata-aware installation, select `model.json` next to `model.rnnn`, or select `model.rnnn` in a folder containing that sidecar. The app validates file and checksum, installs without overwriting older revisions, and selects the new module for the filter slot. When importing a raw `.rnnn` without upstream metadata, the interface explicitly says **Not supplied / Not published**, and uses SHA-256 to distinguish future revisions.

Alternatively copy a complete module folder containing `model.rnnn` and matching `model.json` into `models/rnnoise` and click **Refresh**. A manifest with SHA-256 must match the bytes or the module is not shown and a saved preset using its ID will report that the module is missing/unavailable. No rebuild or network connection is needed.

**Note:** Metadata in third-party/user-provided manifests is self-declared, not a proof of publisher authentication; confirm provenance directly with the source. A developer may use semantic versions, training-suite dates or commits in future releases; these should be recorded in their respective fields and never substituted for each other.

Before distributing new third-party model files, check each source's actual license and provenance. A user-installed model does not imply AuralWeave obtained distribution rights.

## Verification

- Native smoke: standard RNNoise plus all five external modules, 48-kHz stereo finite output.
- Managed tests: registry install/discover/remove, invalid model rejection, preset v7 round-trip, schemas 1-6 unchanged.
- Further hardware QA: subjective voice quality, A/B listening, 192-kHz capture/stream switching, CPU and latency measurement.
