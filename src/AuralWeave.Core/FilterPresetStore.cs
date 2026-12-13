using System.Collections.Immutable;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace AuralWeave.Core;

/// <summary>Only filter state and order are persisted. Audio source/output IDs are never serialized.</summary>
public sealed record FilterPresetStage(FilterKind Kind, bool Enabled, float Parameter,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    EqualizerSettings? Equalizer = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    CompressorSettings? Compressor = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    ImmutableArray<float>? BandGainsDb = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    VstPluginReference? VstPlugin = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    bool VstCommonFiles = false,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    string? RnnoiseModelId = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    RnnoiseResamplingQuality RnnoiseQuality = RnnoiseResamplingQuality.HighQuality,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    float RnnoiseHighBandPercent = 0f,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    DeepFilterNetSettings? DeepFilterNet = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    bool MixToMono = false,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    StereoSwapSettings? StereoSwap = null)
{
    public FilterStage Restore() =>
        new(Guid.NewGuid(), Kind, Enabled, Parameter, Equalizer, Compressor,
            BandGainsDb, VstPlugin, VstCommonFiles, RnnoiseModelId,
            RnnoiseQuality, RnnoiseHighBandPercent, DeepFilterNet, MixToMono, StereoSwap);
}
public sealed record FilterPresetDocument(int SchemaVersion, string Name,
    List<FilterPresetStage> Filters);

public sealed record FilterPresetItem(string Name, string FilePath)
{
    public override string ToString() => Name;
}

public sealed class FilterPresetStore
{
    public const int CurrentSchemaVersion = StereoSwapSchemaVersion;
    private const int StereoSwapSchemaVersion = 11;
    private const int DenoiserOptionsSchemaVersion = 10;
    private const int DeepFilterNetSchemaVersion = 9;
    private const int RnnoiseProcessingSchemaVersion = 8;
    private const int RnnoiseModelsSchemaVersion = 7;
    private const int VstCommonFilesSchemaVersion = 6;
    private const int VstPluginReferenceSchemaVersion = 5;
    private const int VstCardsSchemaVersion = 4;
    private const int ExpandedEqSchemaVersion = 3;
    private const int VoiceFiltersSchemaVersion = 2;
    private const int MaxPresetBytes = 128 * 1024;
    public const string Extension = ".awfilter";
    private static readonly JsonSerializerOptions Options = MakeOptions();

    public string Folder { get; }

    public FilterPresetStore(string folder)
    {
        if (string.IsNullOrWhiteSpace(folder))
            throw new ArgumentException("A preset folder is required.", nameof(folder));
        Folder = Path.GetFullPath(folder);
    }

    private static JsonSerializerOptions MakeOptions()
    {
        var options = new JsonSerializerOptions
        {
            WriteIndented = true,
            PropertyNameCaseInsensitive = false,
            UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
        };
        options.Converters.Add(new JsonStringEnumConverter<FilterKind>(
            JsonNamingPolicy.CamelCase, allowIntegerValues: false));
        return options;
    }

    public IReadOnlyList<FilterPresetItem> List()
    {
        if (!Directory.Exists(Folder)) return [];
        var result = new List<FilterPresetItem>();
        foreach (var path in Directory.EnumerateFiles(Folder, "*" + Extension))
        {
            try
            {
                var preset = ReadFile(path);
                result.Add(new FilterPresetItem(preset.Name, path));
            }
            catch (Exception ex) when (ex is IOException or JsonException or
                                       ArgumentException or UnauthorizedAccessException)
            {
                // One damaged preset must not prevent loading valid presets.
            }
        }
        return result.OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase).ToArray();
    }

    public FilterPresetDocument Create(string name, IEnumerable<FilterStage> filters)
    {
        var cleanName = ValidateName(name);
        var stages = filters.ToArray();
        FilterStageRules.Validate(stages);
        var schema = stages.Any(x => x.Kind == FilterKind.StereoSwap)
            ? StereoSwapSchemaVersion
            : stages.Any(x => x.MixToMono || x.DeepFilterNet?.Model == DeepFilterNetModel.LowLatency)
            ? DenoiserOptionsSchemaVersion
            : stages.Any(x => x.Kind == FilterKind.DeepFilterNet3)
            ? DeepFilterNetSchemaVersion
            : stages.Any(x =>
            x.RnnoiseQuality != RnnoiseResamplingQuality.HighQuality ||
            x.RnnoiseHighBandPercent != 0f)
            ? RnnoiseProcessingSchemaVersion
            : stages.Any(x => x.RnnoiseModelId is not null)
            ? RnnoiseModelsSchemaVersion
            : stages.Any(x => x.VstCommonFiles) ? VstCommonFilesSchemaVersion
            : stages.Any(x => x.VstPlugin is not null) ? VstPluginReferenceSchemaVersion
            : stages.Any(x => x.Kind == FilterKind.Vst2) ? VstCardsSchemaVersion
            : stages.Any(x => FilterStage.ExtendedEqualizerBandCount(x.Kind) != 0)
                ? ExpandedEqSchemaVersion : VoiceFiltersSchemaVersion;
        return new FilterPresetDocument(schema, cleanName,
            stages.Select(x => new FilterPresetStage(
                x.Kind, x.Enabled, x.Parameter, x.Equalizer, x.Compressor, x.BandGainsDb,
                x.VstPlugin, x.VstCommonFiles, x.RnnoiseModelId,
                x.RnnoiseQuality, x.RnnoiseHighBandPercent, x.DeepFilterNet, x.MixToMono,
                x.StereoSwap)).ToList());
    }

    public static List<FilterStage> Restore(FilterPresetDocument preset)
    {
        Validate(preset);
        return preset.Filters.Where(stage => stage.Kind != FilterKind.PitchShift)
            .Select(stage => stage.Restore()).ToList();
    }

    public FilterPresetItem Save(FilterPresetDocument preset, bool overwrite = false)
    {
        Validate(preset);
        Directory.CreateDirectory(Folder);
        var path = Path.Combine(Folder, ValidateName(preset.Name) + Extension);
        WriteFile(path, preset, overwrite);
        return new FilterPresetItem(preset.Name, path);
    }

    public static FilterPresetDocument ReadFile(string path)
    {
        using var input = new FileStream(path, FileMode.Open, FileAccess.Read,
            FileShare.Read, 8192, FileOptions.SequentialScan);
        if (input.Length is < 1 or > MaxPresetBytes)
            throw new InvalidDataException("Preset is empty or exceeds 128 KiB.");
        var preset = JsonSerializer.Deserialize<FilterPresetDocument>(input, Options)
            ?? throw new InvalidDataException("Preset file was empty.");
        Validate(preset);
        return preset;
    }

    public static void WriteFile(string path, FilterPresetDocument preset,
                                  bool overwrite = false)
    {
        Validate(preset);
        var data = JsonSerializer.SerializeToUtf8Bytes(preset, Options);
        if (data.Length > MaxPresetBytes)
            throw new InvalidDataException("Preset exceeds 128 KiB.");
        var full = Path.GetFullPath(path);
        var folder = Path.GetDirectoryName(full)
            ?? throw new ArgumentException("Missing destination folder.", nameof(path));
        Directory.CreateDirectory(folder);
        if (!overwrite && File.Exists(full))
            throw new IOException("A preset with this name already exists.");

        // Never replace the destination with a partial serialized document.
        var temporary = Path.Combine(folder, "." + Guid.NewGuid().ToString("N") + ".tmp");
        try
        {
            File.WriteAllBytes(temporary, data);
            File.Move(temporary, full, overwrite);
        }
        finally
        {
            if (File.Exists(temporary)) File.Delete(temporary);
        }
    }

    public static void Validate(FilterPresetDocument? preset)
    {
        if (preset is null || preset.SchemaVersion is < 1 or > CurrentSchemaVersion ||
            preset.Filters is null)
            throw new InvalidDataException("Unsupported or malformed filter preset format.");
        ValidateName(preset.Name);
        if (preset.Filters.Count > 64)
            throw new InvalidDataException("Too many filter slots.");
        foreach (var stage in preset.Filters)
        {
            if (stage is null)
                throw new InvalidDataException("Filter stage cannot be null.");
            if (preset.SchemaVersion == 1 &&
                (stage.Kind > FilterKind.Limiter || stage.Equalizer is not null || stage.Compressor is not null))
                throw new InvalidDataException("Preset uses filter settings introduced in schema 2.");
            if (preset.SchemaVersion < ExpandedEqSchemaVersion &&
                (FilterStage.ExtendedEqualizerBandCount(stage.Kind) != 0 || stage.BandGainsDb is not null))
                throw new InvalidDataException("Preset uses EQ settings introduced in schema 3.");
            if (preset.SchemaVersion < VstCardsSchemaVersion && stage.Kind == FilterKind.Vst2)
                throw new InvalidDataException("Preset uses a VST Plugin card introduced in schema 4.");
            if (preset.SchemaVersion < VstPluginReferenceSchemaVersion && stage.VstPlugin is not null)
                throw new InvalidDataException("Preset uses a VST plugin reference introduced in schema 5.");
            if (stage.VstCommonFiles &&
                (preset.SchemaVersion < VstCommonFilesSchemaVersion || stage.Kind != FilterKind.Vst2))
                throw new InvalidDataException("The Common Files source requires a VST card and preset schema 6.");
            if (stage.RnnoiseModelId is not null &&
                preset.SchemaVersion < RnnoiseModelsSchemaVersion)
                throw new InvalidDataException("RNNoise model selection requires preset schema 7.");
            if ((stage.RnnoiseQuality != RnnoiseResamplingQuality.HighQuality ||
                 stage.RnnoiseHighBandPercent != 0f) &&
                preset.SchemaVersion < RnnoiseProcessingSchemaVersion)
                throw new InvalidDataException("RNNoise processing mode requires preset schema 8.");
            if ((stage.Kind == FilterKind.DeepFilterNet3 || stage.DeepFilterNet is not null) &&
                preset.SchemaVersion < DeepFilterNetSchemaVersion)
                throw new InvalidDataException("DeepFilterNet3 requires preset schema 9.");
            if ((stage.MixToMono || stage.DeepFilterNet?.Model == DeepFilterNetModel.LowLatency) &&
                preset.SchemaVersion < DenoiserOptionsSchemaVersion)
                throw new InvalidDataException("Mono denoising and DeepFilterNet3 Low require preset schema 10.");
            if ((stage.Kind == FilterKind.StereoSwap || stage.StereoSwap is not null) &&
                preset.SchemaVersion < StereoSwapSchemaVersion)
                throw new InvalidDataException("Stereo Swap requires preset schema 11.");
            if (stage.Kind == FilterKind.PitchShift &&
                (preset.SchemaVersion != VoiceFiltersSchemaVersion ||
                 stage.Parameter is not (>= -12f and <= 12f) ||
                 stage.Equalizer is not null || stage.Compressor is not null || stage.MixToMono))
                throw new InvalidDataException("Invalid legacy Pitch Shift entry.");
        }
        FilterStageRules.Validate(preset.Filters.Where(stage => stage.Kind != FilterKind.PitchShift)
            .Select(stage => stage.Restore()));
    }

    private static string ValidateName(string? name)
    {
        var result = name?.Trim();
        if (string.IsNullOrWhiteSpace(result) || result.Length > 80 ||
            result is "." or ".." || result.EndsWith('.') || result.EndsWith(' ') ||
            result.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
            result.Contains(Path.DirectorySeparatorChar) ||
            result.Contains(Path.AltDirectorySeparatorChar))
            throw new ArgumentException("Preset name must be 1–80 filename-safe characters.");
        return result;
    }
}
