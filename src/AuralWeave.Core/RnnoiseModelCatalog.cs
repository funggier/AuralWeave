using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AuralWeave.Core;

/// <summary>
/// Portable RNNoise model modules. Model version, training suite, repository
/// commit and RNNoise file-format revision are separate, non-interchangeable
/// properties. Modules never require a native engine rebuild.
/// </summary>
public sealed record RnnoiseModelInfo(
    string? Id, string Name, string Description, string? Path,
    RnnoiseModelManifest? Metadata = null)
{
    public bool BuiltIn => Id is null;

    public string DisplayName
    {
        get
        {
            if (BuiltIn) return "Standard (built-in) · Xiph RNNoise v0.1.1";
            var identity = Metadata?.TrainingSuite ?? Name;
            var publisher = Metadata?.Publisher is { Length: > 0 } author
                ? author + " / " : "";
            var version = string.IsNullOrWhiteSpace(Metadata?.ModelVersion)
                ? "" : $" · version {Metadata!.ModelVersion}";
            var fingerprint = Metadata?.Sha256 is { Length: 64 } sha
                ? $" · SHA {sha[..8]}" : "";
            return publisher + identity + version + fingerprint;
        }
    }

    public string Details
    {
        get
        {
            if (BuiltIn)
                return "Publisher: Xiph.Org · Engine: RNNoise v0.1.1 · " +
                    "Model: built-in Standard · Standalone model version: not published.\n" +
                    "The model is embedded and cannot be removed.";
            var m = Metadata;
            if (m is null) return Description;
            var publisher = string.IsNullOrWhiteSpace(m.Publisher) ? "Not supplied" : m.Publisher;
            var model = string.IsNullOrWhiteSpace(m.ModelName) ? Name : m.ModelName;
            var version = string.IsNullOrWhiteSpace(m.ModelVersion)
                ? "Not published / unknown" : m.ModelVersion;
            var suite = string.IsNullOrWhiteSpace(m.TrainingSuite)
                ? "Not supplied" : m.TrainingSuite;
            var sourceFile = string.IsNullOrWhiteSpace(m.OriginalFileName)
                ? "Not supplied" : m.OriginalFileName;
            var commit = string.IsNullOrWhiteSpace(m.SourceRevision)
                ? "Not supplied" : m.SourceRevision;
            var fileFormat = m.ModelFormatVersion is { } fileRevision
                ? $"rnnoise-nu model file v{fileRevision}" : "Not supplied";
            var hash = string.IsNullOrWhiteSpace(m.Sha256)
                ? "Unrecorded (legacy module)" : m.Sha256;
            return $"Publisher: {publisher} · Model: {model} · Model version: {version}\n" +
                $"Training suite: {suite} · Original file: {sourceFile}\n" +
                $"Source revision: {commit} · File format: {fileFormat}\n" +
                $"SHA-256: {hash}\n" +
                $"Training purpose: {Description}\nSource: {m.Source}";
        }
    }

    public override string ToString() => DisplayName;
}

/// <summary>
/// Schema 1 legacy properties precede schema 2's optional provenance fields;
/// old manifests remain readable with their originally stored stable IDs.
/// </summary>
public sealed record RnnoiseModelManifest(
    int SchemaVersion, string Id, string Name, string Description,
    string Source, string License,
    string? Publisher = null,
    string? ModelName = null,
    string? ModelVersion = null,
    string? TrainingSuite = null,
    string? OriginalFileName = null,
    string? SourceRevision = null,
    int? ModelFormatVersion = null,
    string? Sha256 = null);

public sealed class RnnoiseModelCatalog
{
    public const string WeightFile = "model.rnnn";
    public const string ManifestFile = "model.json";
    public const long MaxModelBytes = 16 * 1024 * 1024;
    private static readonly Regex SafeId = new("^[a-z0-9][a-z0-9_-]{0,63}$",
        RegexOptions.CultureInvariant | RegexOptions.Compiled);
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = false, WriteIndented = true
    };
    public static RnnoiseModelInfo Standard { get; } =
        new(null, "Standard (built-in)",
            "Original Xiph RNNoise v0.1.1 Standard model", null);

    public string Root { get; }

    public RnnoiseModelCatalog(string root)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(root);
        Root = Path.GetFullPath(root);
    }

    public static RnnoiseModelCatalog Portable() =>
        new(Path.Combine(AppContext.BaseDirectory, "models", "rnnoise"));

    public static bool IsValidId(string? id) =>
        !string.IsNullOrWhiteSpace(id) && SafeId.IsMatch(id) && id != "standard";

    private string ModuleFolder(string id) => Path.Combine(Root, id);

    private static bool IsOrdinaryDirectory(string path) =>
        Directory.Exists(path) &&
        !new DirectoryInfo(path).Attributes.HasFlag(FileAttributes.ReparsePoint);

    private static bool IsOrdinaryFile(string path) =>
        File.Exists(path) &&
        !new FileInfo(path).Attributes.HasFlag(FileAttributes.ReparsePoint);

    private static string HashFile(string path)
    {
        using var input = new FileStream(path, FileMode.Open, FileAccess.Read,
            FileShare.Read, 8192, FileOptions.SequentialScan);
        return Convert.ToHexString(SHA256.HashData(input));
    }

    private static bool ValidManifest(RnnoiseModelManifest? manifest, string id)
    {
        if (manifest is null || manifest.Id != id ||
            manifest.SchemaVersion is not (1 or 2) ||
            string.IsNullOrWhiteSpace(manifest.Name) || manifest.Name.Length > 160 ||
            manifest.Name.Any(char.IsControl) ||
            manifest.Description is null || manifest.Description.Length > 2000 ||
            string.IsNullOrWhiteSpace(manifest.Source) || manifest.Source.Length > 2048 ||
            manifest.License is null || manifest.License.Length > 1000)
            return false;
        if (manifest.SchemaVersion == 1)
            return manifest.Sha256 is null ||
                (manifest.Sha256.Length == 64 && manifest.Sha256.All(Uri.IsHexDigit));
        // Schema 2 identifies the exact weight revision as well as its provenance.
        return manifest.Sha256 is { Length: 64 } sha && sha.All(Uri.IsHexDigit) &&
            manifest.ModelFormatVersion == 1 &&
            !string.IsNullOrWhiteSpace(manifest.ModelName) &&
            manifest.ModelName.Length <= 160 &&
            !string.IsNullOrWhiteSpace(manifest.Publisher) &&
            manifest.Publisher.Length <= 160 &&
            (manifest.ModelVersion is null || manifest.ModelVersion.Length <= 80) &&
            (manifest.TrainingSuite is null || manifest.TrainingSuite.Length <= 160) &&
            (manifest.OriginalFileName is null || manifest.OriginalFileName.Length <= 160) &&
            (manifest.SourceRevision is null || manifest.SourceRevision.Length <= 128);
    }

    public IReadOnlyList<RnnoiseModelInfo> List()
    {
        var entries = new List<RnnoiseModelInfo> { Standard };
        if (!Directory.Exists(Root)) return entries;
        foreach (var folder in Directory.EnumerateDirectories(Root))
        {
            if (!IsOrdinaryDirectory(folder)) continue;
            var id = Path.GetFileName(folder);
            if (!IsValidId(id)) continue;
            var weights = Path.Combine(folder, WeightFile);
            var manifest = Path.Combine(folder, ManifestFile);
            if (!IsOrdinaryFile(weights) || !IsOrdinaryFile(manifest)) continue;
            try
            {
                var bytes = new FileInfo(weights).Length;
                if (bytes is < 100 or > MaxModelBytes) continue;
                var data = JsonSerializer.Deserialize<RnnoiseModelManifest>(
                    File.ReadAllText(manifest), JsonOptions);
                if (!ValidManifest(data, id)) continue;
                // An edited model must not silently inherit another revision's
                // identity or a saved preset's references.
                if (data!.Sha256 is not null &&
                    !HashFile(weights).Equals(data.Sha256, StringComparison.OrdinalIgnoreCase))
                    continue;
                entries.Add(new RnnoiseModelInfo(id, data.Name, data.Description,
                    weights, data));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or
                                       JsonException or ArgumentException) { }
        }
        return [entries[0], .. entries.Skip(1).OrderBy(
            x => x.DisplayName, StringComparer.OrdinalIgnoreCase)];
    }

    public string ResolvePath(string id)
    {
        if (!IsValidId(id))
            throw new ArgumentException("Invalid RNNoise module ID.", nameof(id));
        var item = List().FirstOrDefault(x => x.Id == id);
        if (item is null || item.Path is null)
            throw new FileNotFoundException(
                $"RNNoise module '{id}' is unavailable, missing or has mismatched weights. " +
                "Restore the original model or select another module.");
        return item.Path;
    }

    /// <summary>
    /// Import a self-describing module (model.json + model.rnnn). Version,
    /// upstream name and publisher come from that manifest, never guessed.
    /// If the same ID is reused for different weights, store a separate
    /// digest-qualified module without overwriting the prior revision.
    /// </summary>
    public RnnoiseModelInfo InstallModule(string manifestPath, Func<string, bool> validate)
    {
        ArgumentNullException.ThrowIfNull(validate);
        var full = Path.GetFullPath(manifestPath);
        if (!IsOrdinaryFile(full) ||
            !Path.GetFileName(full).Equals(ManifestFile, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Choose model.json from a RNNoise module folder.");
        var supplied = JsonSerializer.Deserialize<RnnoiseModelManifest>(
            File.ReadAllText(full), JsonOptions)
            ?? throw new InvalidDataException("The RNNoise module manifest is empty.");
        if (!IsValidId(supplied.Id) || !ValidManifest(supplied, supplied.Id))
            throw new InvalidDataException("RNNoise module metadata is unsupported or malformed.");
        var sourceModel = Path.Combine(Path.GetDirectoryName(full)!, WeightFile);
        if (!IsOrdinaryFile(sourceModel))
            throw new FileNotFoundException("The module's model.rnnn was not found.");
        var fileSize = new FileInfo(sourceModel).Length;
        if (fileSize is < 100 or > MaxModelBytes || !validate(sourceModel))
            throw new InvalidDataException("RNNoise module weights are incompatible or too large.");
        var sha = HashFile(sourceModel);
        if (supplied.Sha256 is not null &&
            !sha.Equals(supplied.Sha256, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("RNNoise module hash does not match model.json.");
        var duplicate = List().FirstOrDefault(x => x.Sha256Equals(sha));
        if (duplicate is not null) return duplicate;

        var id = supplied.Id;
        if (Directory.Exists(ModuleFolder(id)))
            id = id[..Math.Min(id.Length, 48)] + "-" + sha[..12].ToLowerInvariant();
        if (!IsValidId(id) || Directory.Exists(ModuleFolder(id)))
            throw new IOException($"RNNoise module ID '{id}' is already in use.");

        var updated = supplied with
        {
            SchemaVersion = 2,
            Id = id,
            Publisher = string.IsNullOrWhiteSpace(supplied.Publisher)
                ? "Not supplied" : supplied.Publisher,
            ModelName = string.IsNullOrWhiteSpace(supplied.ModelName)
                ? supplied.Name : supplied.ModelName,
            OriginalFileName = string.IsNullOrWhiteSpace(supplied.OriginalFileName)
                ? WeightFile : supplied.OriginalFileName,
            ModelFormatVersion = 1,
            Sha256 = sha
        };
        Directory.CreateDirectory(Root);
        var staging = ModuleFolder(".staging-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(staging);
            var installedModel = Path.Combine(staging, WeightFile);
            File.Copy(sourceModel, installedModel);
            if (!HashFile(installedModel).Equals(sha, StringComparison.OrdinalIgnoreCase) ||
                !validate(installedModel))
                throw new InvalidDataException("Copied RNNoise weights did not validate.");
            File.WriteAllText(Path.Combine(staging, ManifestFile),
                JsonSerializer.Serialize(updated, JsonOptions));
            Directory.Move(staging, ModuleFolder(id));
        }
        finally
        {
            if (Directory.Exists(staging)) Directory.Delete(staging, recursive: true);
        }
        return List().First(x => x.Id == id);
    }

    /// <summary>
    /// Install a plain .rnnn model without inventing its publisher or release
    /// version. The SHA fingerprint protects revisions with equal filenames.
    /// </summary>
    public RnnoiseModelInfo Install(string source, Func<string, bool> validate)
    {
        ArgumentNullException.ThrowIfNull(validate);
        var sourcePath = Path.GetFullPath(source);
        if (!IsOrdinaryFile(sourcePath))
            throw new InvalidDataException("Expected an ordinary RNNoise model file.");
        var info = new FileInfo(sourcePath);
        if (info.Length is < 100 or > MaxModelBytes ||
            !sourcePath.EndsWith(".rnnn", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Expected a regular RNNoise .rnnn model up to 16 MiB.");
        // A sibling manifest is intentional model provenance. Preserve it if
        // the user selects model.rnnn rather than model.json.
        var siblingManifest = Path.Combine(Path.GetDirectoryName(sourcePath)!, ManifestFile);
        if (Path.GetFileName(sourcePath).Equals(WeightFile, StringComparison.OrdinalIgnoreCase) &&
            IsOrdinaryFile(siblingManifest))
            return InstallModule(siblingManifest, validate);
        if (!validate(sourcePath))
            throw new InvalidDataException("RNNoise model is incompatible with the v0.1.1 runtime.");

        var sha = HashFile(sourcePath);
        // The same weights can be discovered under a legacy installation ID.
        var previouslyInstalled = List().FirstOrDefault(x =>
            x.Sha256Equals(sha));
        if (previouslyInstalled is not null) return previouslyInstalled;

        var originalFileName = Path.GetFileName(sourcePath);
        var stem = Path.GetFileNameWithoutExtension(sourcePath).ToLowerInvariant();
        var slug = Regex.Replace(stem, "[^a-z0-9_-]+", "-").Trim('-');
        if (!IsValidId(slug)) slug = "rnnoise-model";
        // Source filename is not proof of an upstream version or model name.
        // The digest differentiates revisions even if they reuse a filename.
        var id = slug[..Math.Min(slug.Length, 48)] + "-" + sha[..12].ToLowerInvariant();
        if (!IsValidId(id)) throw new InvalidDataException("Invalid generated module ID.");

        Directory.CreateDirectory(Root);
        var staging = ModuleFolder(".staging-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(staging);
            var modelFile = Path.Combine(staging, WeightFile);
            File.Copy(sourcePath, modelFile);
            if (!HashFile(modelFile).Equals(sha, StringComparison.OrdinalIgnoreCase) ||
                !validate(modelFile))
                throw new InvalidDataException("Copied RNNoise model changed or failed validation.");

            var manifest = new RnnoiseModelManifest(2, id, originalFileName,
                "User supplied .rnnn weights (original training purpose unknown)",
                "User supplied local file (unverified provenance)",
                "Not supplied — check the original publisher",
                Publisher: "Not supplied",
                ModelName: originalFileName,
                OriginalFileName: originalFileName,
                ModelFormatVersion: 1,
                Sha256: sha);
            File.WriteAllText(Path.Combine(staging, ManifestFile),
                JsonSerializer.Serialize(manifest, JsonOptions));
            if (Directory.Exists(ModuleFolder(id)))
            {
                // Never overwrite an older installed model with a mismatching
                // manifest or a collided revision.
                throw new IOException(
                    $"Module ID '{id}' is already in use. Check its files before installing.");
            }
            Directory.Move(staging, ModuleFolder(id));
        }
        finally
        {
            if (Directory.Exists(staging)) Directory.Delete(staging, recursive: true);
        }
        return List().First(x => x.Id == id);
    }

    public void Remove(string id)
    {
        if (!IsValidId(id))
            throw new ArgumentException("Cannot remove built-in RNNoise Standard.");
        var folder = ModuleFolder(id);
        if (!IsOrdinaryDirectory(folder))
            throw new DirectoryNotFoundException(
                "RNNoise model is missing or not a regular directory.");
        if (List().All(x => x.Id != id))
            throw new InvalidDataException(
                "RNNoise module manifest or weight checksum is invalid.");
        Directory.Delete(folder, recursive: true);
    }
}

internal static class RnnoiseModelInfoExtensions
{
    internal static bool Sha256Equals(this RnnoiseModelInfo model, string sha) =>
        model.Metadata?.Sha256 is { } pinned &&
        pinned.Equals(sha, StringComparison.OrdinalIgnoreCase);
}
