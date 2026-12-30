// SPDX-License-Identifier: MIT
using Cgs3ds.Converter;

if (args.Length is < 1 or > 2 || args[0].StartsWith('-'))
{
    Console.Error.WriteLine("Usage: cgs3ds-convert <game folder> [output.cgspack]");
    return 2;
}

try
{
    var folder = Path.GetFullPath(args[0]);
    var game = GameLoader.Load(folder);
    foreach (var warning in game.Warnings)
        Console.Error.WriteLine($"warning: {warning}");

    var output = args.Length > 1 ? args[1] : Path.Combine("packs", FileName(game.Definition.Name) + ".cgspack");
    var pack = PackWriter.Write(game);
    if (Path.GetDirectoryName(Path.GetFullPath(output)) is { } directory)
        Directory.CreateDirectory(directory);
    File.WriteAllBytes(output, pack);
    Console.WriteLine($"{output}: {game.Cards.Count} cards, {game.Decks.Count} decks, {pack.Length / 1024} KB");
    return 0;
}
catch (Exception e) when (e is ConversionException or IOException or UnauthorizedAccessException)
{
    Console.Error.WriteLine($"error: {e.Message}");
    return 1;
}

static string FileName(string name) =>
    string.Concat(name.Select(c => char.IsAsciiLetterOrDigit(c) || c is '-' or '_' ? c : '-'));
