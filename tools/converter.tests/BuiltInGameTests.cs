// SPDX-License-Identifier: MIT
using Newtonsoft.Json.Linq;
using SkiaSharp;

namespace Cgs3ds.Converter.Tests;

/// <summary>
/// Converts CGS's own copies of its built-in games. They are not in this repository: set
/// CGS_GAMES_DIR to Card-Game-Simulator/Assets/StreamingAssets to run these tests.
/// </summary>
public class BuiltInGameTests
{
    [SkippableTheory]
    [InlineData("Standard Playing Cards", 108, "Standard 52-card Deck", 52)]
    [InlineData("Mahjong", 42, "Traditional Mahjong Deck", 144)]
    [InlineData("Dominoes", 55, "Double Six Dominoes", 28)]
    public void ConvertsCompletely(string name, int cards, string deck, int deckSize)
    {
        var root = Environment.GetEnvironmentVariable("CGS_GAMES_DIR");
        Skip.If(string.IsNullOrEmpty(root), "CGS_GAMES_DIR is not set");
        var folder = Path.Combine(root, name + "@www.cardgamesimulator.com");

        var game = GameLoader.Load(folder);
        Assert.Empty(game.Warnings);
        var pack = new PackReader(PackWriter.Write(game));

        Assert.Equal(cards, pack.Cards.Count);
        Assert.Equal(deckSize, pack.Decks[deck].Sum(entry => entry.Count));
        Assert.Contains(deck, pack.Meta["gameStartDecks"]!.Select(x => (string?)x));

        Assert.Equal(10, pack.Meta["languages"]!.Count());
        Assert.NotNull(pack.Language("es").Labels[1]);

        // Every source card is there under its own name, with its own picture.
        foreach (var source in JArray.Parse(File.ReadAllText(Path.Combine(folder, "AllCards.json"))))
        {
            var card = pack.Cards.Single(c => c.Id == (string?)source["id"]);
            Assert.Equal((string?)source["name"], card.Name);
            var file = Path.Combine(folder, "sets", (string)source["set"]!, card.Id + ".png");
            AssertMatches(file, pack.Zoom(card.Image), 30);
            AssertMatches(file, pack.Thumbnail(card.Image), 24);
        }
    }

    /// <summary>Compares with SkiaSharp's own downscale, over white, as a signal-to-noise ratio in dB.</summary>
    private static void AssertMatches(string file, DecodedTexture actual, double minimum)
    {
        using var source = SKBitmap.Decode(file);
        using var expected = source.Resize(new SKImageInfo(actual.Width, actual.Height),
            new SKSamplingOptions(SKFilterMode.Linear, SKMipmapMode.Linear));
        double error = 0;
        for (var i = 0; i < actual.Width * actual.Height; i++)
        {
            var color = expected.GetPixel(i % actual.Width, i / actual.Width);
            var p = actual.Pixels.AsSpan(i * 4, 4);
            double Over(int value, int alpha) => value * alpha / 255.0 + 255 - alpha;
            error += Math.Pow(Over(color.Red, color.Alpha) - Over(p[0], p[3]), 2)
                     + Math.Pow(Over(color.Green, color.Alpha) - Over(p[1], p[3]), 2)
                     + Math.Pow(Over(color.Blue, color.Alpha) - Over(p[2], p[3]), 2);
        }

        var ratio = 10 * Math.Log10(255 * 255 / (error / (actual.Width * actual.Height * 3)));
        Assert.True(ratio >= minimum, $"{file}: {ratio:F1} dB at {actual.Width}x{actual.Height}");
    }
}
