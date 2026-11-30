using System.Text.Json;
using System.Text.RegularExpressions;

namespace AuralWeave.Core;

/// <summary>
/// Portable RNNoise module registry. Each module is a folder containing
/// model.rnnn and model.json; Standard remains embedded in the native library.
/// No code rebuild is necessary when adding/removing compatible modules.
/// </summary>
public sealed record RnnoiseModelInfo(string? Id, string Name, string Description, string? Path)
{
    public bool BuiltIn => Id is null;
    public override string ToString() => Name;
}

public sealed record RnnoiseModelManifest(int SchemaVersion, string Id,
    string Name, string Description, string Source, string License);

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
        new(null, "Standard (built-in)", "Original Xiph RNNoise v0.1.1", null);

    public string Root { get; }

    public RnnoiseModelCatalog(string root)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(root);
        Root = System.IO.Path.GetFullPath(root);
    }

    public static RnnoiseModelCatalog Portable() =>
        new(System.IO.Path.Combine(AppContext.BaseDirectory, "models", "rnnoise"));

    public static bool IsValidId(string? id) =>
        !string.IsNullOrWhiteSpace(id) && SafeId.IsMatch(id) && id != "standard";

    private string ModuleFolder(string id) =>
        System.IO.Path.Combine(Root, id);

    private static bool IsOrdinaryDirectory(string path) =>
        Directory.Exists(path) &&
        !new DirectoryInfo(path).Attributes.HasFlag(FileAttributes.ReparsePoint);

    private static bool IsOrdinaryFile(string path) =>
        File.Exists(path) &&
        !new FileInfo(path).Attributes.HasFlag(FileAttributes.ReparsePoint);

    public IReadOnlyList<RnnoiseModelInfo> List()
    {
        var entries = new List<RnnoiseModelInfo> { Standard };
        if (!Directory.Exists(Root)) return entries;
        foreach (var folder in Directory.EnumerateDirectories(Root))
        {
            if (!IsOrdinaryDirectory(folder)) continue;
            var id = System.IO.Path.GetFileName(folder);
            if (!IsValidId(id)) continue;
            var weights = System.IO.Path.Combine(folder, WeightFile);
            var manifest = System.IO.Path.Combine(folder, ManifestFile);
            if (!IsOrdinaryFile(weights) || !IsOrdinaryFile(manifest)) continue;
            try
            {
                var bytes = new FileInfo(weights).Length;
                if (bytes is < 100 or > MaxModelBytes) continue;
                var info = JsonSerializer.Deserialize<RnnoiseModelManifest>(
                    File.ReadAllText(manifest), JsonOptions);
                if (info is not { SchemaVersion: 1 } || info.Id != id ||
                    string.IsNullOrWhiteSpace(info.Name) || info.Name.Length > 120 ||
                    info.Name.Any(char.IsControl) || info.Description is null ||
                    info.Description.Length > 1000) continue;
                entries.Add(new RnnoiseModelInfo(id, info.Name, info.Description, weights));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or
                                       JsonException or ArgumentException) { }
        }
        return [entries[0], .. entries.Skip(1).OrderBy(x => x.Name, StringComparer.OrdinalIgnoreCase)];
    }

    public string ResolvePath(string id)
    {
        if (!IsValidId(id)) throw new ArgumentException("Invalid RNNoise module ID.", nameof(id));
        var item = List().FirstOrDefault(x => x.Id == id);
        if (item is null || item.Path is null)
            throw new FileNotFoundException($"RNNoise module '{id}' is missing. Install it or select Standard.");
        return item.Path;
    }

    public RnnoiseModelInfo Install(string source, Func<string, bool> validate)
    {
        ArgumentNullException.ThrowIfNull(validate);
        var sourcePath = System.IO.Path.GetFullPath(source);
        var info = new FileInfo(sourcePath);
        if (!IsOrdinaryFile(sourcePath) || info.Length is < 100 or > MaxModelBytes ||
            !sourcePath.EndsWith(".rnnn", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Expected a regular RNNoise .rnnn model up to 16 MiB.");
        if (!validate(sourcePath))
            throw new InvalidDataException("RNNoise model is incompatible with the v0.1.1 runtime.");
        var stem = System.IO.Path.GetFileNameWithoutExtension(sourcePath).ToLowerInvariant();
        var id = Regex.Replace(stem, "[^a-z0-9_-]+", "-").Trim('-');
        if (!IsValidId(id)) id = "rnnoise-model";
        var baseId = id;
        for (var index = 2; Directory.Exists(ModuleFolder(id)); index++)
            id = baseId[..Math.Min(baseId.Length, 52)] + "-" + index;
        Directory.CreateDirectory(Root);
        var staging = ModuleFolder(".staging-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(staging);
            File.Copy(sourcePath, System.IO.Path.Combine(staging, WeightFile));
            var manifest = new RnnoiseModelManifest(1, id,
                System.IO.Path.GetFileNameWithoutExtension(sourcePath),
                "Imported RNNoise model", "User supplied", "Check upstream model license");
            File.WriteAllText(System.IO.Path.Combine(staging, ManifestFile),
                JsonSerializer.Serialize(manifest, JsonOptions));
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
        if (!IsValidId(id)) throw new ArgumentException("Cannot remove built-in RNNoise Standard.");
        var folder = ModuleFolder(id);
        if (!IsOrdinaryDirectory(folder))
            throw new DirectoryNotFoundException("RNNoise model is missing or not a regular directory.");
        // Do not delete user content from an unknown/nonconforming directory.
        if (List().All(x => x.Id != id))
            throw new InvalidDataException("RNNoise module manifest is invalid.");
        Directory.Delete(folder, recursive: true);
    }
}
