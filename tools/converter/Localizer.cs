// SPDX-License-Identifier: MIT
using System.Security.Cryptography;
using System.Text;
using FinolDigital.Cgs.Json;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Cgs3ds.Converter;

/// <summary>
/// Finds the translations of a game: in cgs.json, in files next to it, or among those CGS has downloaded to
/// the game's folder. The converter itself never downloads anything.
/// </summary>
public sealed class Localizer(string folder, CardGame game, List<string> warnings)
{
    private readonly string _root = Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar);

    /// <summary>What to show in each language. Where a language lacks something, it shows its fallback.</summary>
    public List<(string Code, LocalizationContext Texts)> Load(IEnumerable<GameCard> cards, IEnumerable<Set> sets,
        IEnumerable<string> decks)
    {
        if (game.Localization is not { } manifest)
            return [];
        if (!manifest.IsUsable || manifest.Locales == null)
        {
            warnings.Add("localization: it is not valid, so it was skipped");
            return [];
        }

        var state = ReadState();
        var origin = DefinitionOrigin(state);
        var catalogs = new Dictionary<string, LocalizationCatalogDocument>(StringComparer.OrdinalIgnoreCase);
        foreach (var (code, source) in manifest.Locales.Where(locale => locale.Value?.Url != null))
        {
            if (ReadCatalog(code, LocalizationOrigin.Resolve(source.Url!, origin), state) is { } catalog)
                catalogs[code] = catalog;
            else
                warnings.Add($"language {code}: {source.Url} was not found. Open the game in CGS in that language first");
        }

        var targets = new LocalizationTargets(game, cards.Select(card => card.Card), sets, decks);
        return manifest.Locales.Where(locale => locale.Value != null)
            .Where(locale => locale.Value.Url == null || catalogs.ContainsKey(locale.Key))
            .Select(locale => (locale.Key, new LocalizationContext(targets, locale.Key, catalogs, origin))).ToList();
    }

    private JObject? ReadState()
    {
        var path = Physical(Path.Combine(_root, "localization", "state.json"));
        try
        {
            return path != null && JObject.Parse(File.ReadAllText(path)) is { } state && (int?)state["version"] == 1
                ? state
                : null;
        }
        catch (Exception e) when (e is JsonException or IOException or FormatException or ArgumentException)
        {
            return null;
        }
    }

    /// <summary>Where cgs.json came from, which relative links in it start from.</summary>
    private LocalizationOrigin? DefinitionOrigin(JObject? state)
    {
        var file = Path.Combine(_root, "cgs.json");
        var hash = Hash(File.ReadAllBytes(file));
        if (Physical(file + ".origin-unavailable") is { } marker && File.ReadAllText(marker) == hash)
            return null;
        if (state?["definitionOrigin"] is not JObject recorded || (string?)recorded["kind"] == "bundled")
            return LocalizationOrigin.Bundled(_root, file, Physical);
        return (string?)recorded["kind"] == "remote" && (string?)recorded["documentSha256"] == hash
            ? Remote((string?)recorded["url"])
            : null;
    }

    private LocalizationCatalogDocument? ReadCatalog(string code, Uri? uri, JObject? state)
    {
        if (uri == null)
            return null;
        string? path;
        LocalizationOrigin? origin;
        if (uri.IsFile)
        {
            path = Physical(uri.LocalPath);
            origin = LocalizationOrigin.Bundled(_root, uri.LocalPath, Physical);
        }
        else
        {
            var entry = (state?["entries"] as JObject)?.PropertyValues().OfType<JObject>().FirstOrDefault(entry =>
                entry["identity"] is JObject identity && (string?)identity["category"] == "catalogs" &&
                (string?)identity["locale"] == code.ToLowerInvariant() && (string?)identity["source"] == uri.AbsoluteUri);
            path = (string?)entry?["file"] is { Length: > 0 } name
                ? Physical(Path.Combine(_root, "localization", "catalogs", name))
                : null;
            origin = Remote((string?)entry?["origin"]);
        }

        if (path == null)
            return null;
        try
        {
            var text = new UTF8Encoding(false, true).GetString(File.ReadAllBytes(path)).TrimStart('\uFEFF');
            return LocalizationJson.ReadCatalog(text).Value is { } catalog
                ? new LocalizationCatalogDocument(catalog, origin)
                : null;
        }
        catch (Exception e) when (e is JsonException or IOException or ArgumentException)
        {
            return null;
        }
    }

    private static LocalizationOrigin? Remote(string? url) =>
        Uri.TryCreate(url, UriKind.Absolute, out var uri) && uri.Scheme is "http" or "https"
            ? LocalizationOrigin.Remote(uri!)
            : null;

    /// <summary>The path if it exists inside the game's folder without following links, or null.</summary>
    private string? Physical(string path)
    {
        var full = Path.GetFullPath(path).TrimEnd(Path.DirectorySeparatorChar);
        if (full != _root && !full.StartsWith(_root + Path.DirectorySeparatorChar))
            return null;
        if (!File.Exists(full) && !Directory.Exists(full))
            return null;
        for (var part = full; part != _root; part = Path.GetDirectoryName(part)!)
            if (new FileInfo(part).LinkTarget != null)
                return null;
        return full;
    }

    private static string Hash(byte[] data) => Convert.ToHexStringLower(SHA256.HashData(data));
}
