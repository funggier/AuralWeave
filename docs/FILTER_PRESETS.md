# Filter Presets (Studio)

## Portable data

Preset storage: `presets/filters/*.awfilter` relative to the executable directory (the portable folder may be relocated). No user profile or registry dependency is added for this feature.

The files contain `Name` and an ordered `Filters` array. Presets with **EQ (5 Band)** or **EQ (7 Band)** use `SchemaVersion=3` and store optional `BandGainsDb` values from low to high frequency. Presets with the earlier filters continue to use schema 2. The `equalizer` entry and its `Equalizer` object still represent **EQ (3 Band)**. Schema 1 and 2 presets remain readable.

When loading or importing a v0.4.0 preset, the app skips the retired Pitch Shift stage and reports it in the status line. The other filters keep their settings and order. Loading a preset leaves its file on disk as it was.

**Never included:** Sound Input choice, audio endpoint IDs, Sound Output choices, output gains/mute, Windows hardware identification, or route session state.

Presets with **VST Plugin (Common Files)** use schema 6 and restore the card's scan mode, including empty cards. Schema 4 empty VST cards and schema 5 plugin references load as **VST Plugin (Custom Location)**. A selected VST2 or VST3 effect is stored as a module path and its SHA-256 file identity. Paths inside the portable folder are relative to the app. External paths are absolute. This portable copy automatically reopens unchanged plugin files it previously loaded. If the file is missing, the VST card opens empty. Save effect parameters in the plugin's own editor. [VST Plugin guide](VST_PLUGINS.md)

## Controls

Presets with the standard **DeepFilterNet3** stage use schema 9. They store the stage's attenuation limit, resampling quality and high-band mix. DeepFilterNet3 runs at 48 kHz internally. At 0 dB the stage bypasses processing, and 0% high-band mix leaves the original frequencies above 24 kHz out of the processed signal.

Presets using **DeepFilterNet3 Low** or **Mono (Mix L/R)** in either denoiser use schema 10. The mono option averages left and right before denoising and copies the result to both channels. Presets saved with the standard model and stereo channel mode still use their earlier schema.

Presets with **Stereo Swap** use schema 11 and store **Adjust output gain** and both output gain values. Turning off gain adjustment keeps the saved values available for later. Every running window maintains its own live filter chain. When two windows use the same portable folder, save a different preset name for each chain.

- **SAVE:** saves named local preset; prompts before overwrite.
- **LOAD:** selects an existing local preset and replaces the current filter chain only.
- **IMPORT:** choose an `.awfilter` file from any folder; validate; load it; then add it to local presets, prompting before overwrite.
- **EXPORT:** choose a destination for the current filters in `.awfilter` format.

Validation rejects unknown filter kinds, invalid parameter ranges, unsupported format version, duplicate slot IDs (internal), more than 64 slots, too-large files, or unexpected properties. The loading path builds the native graph before changing the visible Studio list, so rejected presets should not alter the active filter chain.

Settings and sound devices remain independent from all preset operations.

## Future enhancements

Preset rename/delete actions, optional grouping and preset descriptions can be implemented without expanding the preset format to include sound devices.
