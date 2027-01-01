// SPDX-License-Identifier: MIT
using SkiaSharp;

namespace Cgs3ds.Converter.Tests;

/// <summary>Converts a small made-up game.</summary>
public sealed class ConverterTests : IDisposable
{
    private readonly string _folder = Directory.CreateTempSubdirectory("cgs3ds-test").FullName;

    private const string Definition = """
        {
          "name": "Test Game", "autoUpdateUrl": "https://example.com/cgs.json", "cardSize": { "x": 2, "y": 3 },
          "cardBackFaceImageUrls": [{ "id": "ALT", "url": "https://example.com/ALT.png" }],
          "cardProperties": [
            { "name": "kind", "type": "stringEnum" },
            { "name": "power", "type": "integer", "display": "Power", "displayEmpty": "-" },
            { "name": "tags", "type": "stringList" }
          ],
          "enums": [{ "property": "kind", "values": { "0x1": "Fire", "0x2": "Water" } }],
          "deckFileTxtId": "id",
          "extras": [{ "group": "Side", "property": "kind", "value": "Fire" }],
          "deckUrls": [{ "name": "Starter", "url": "https://example.com/Starter.txt" }],
          "gameStartDecks": [{ "name": "Starter", "url": "https://example.com/Starter.txt" }]
        }
        """;

    private const string Cards = """
        [
          { "id": "z", "name": "Zebra", "set": "S1", "kind": "0x3", "power": 5, "tags": ["a", "b"] },
          { "id": "p", "name": "Pokémon é", "set": "S1", "kind": "0x2", "backs": ["", "ALT"] },
          { "id": "r1", "name": "Ant (Red)", "set": "S1", "kind": "0x1", "power": "2020-01-01T00:00:00Z" },
          { "id": "a2", "name": "Ant", "set": "S2" },
          { "id": "a1", "name": "Ant", "set": "S1" }
        ]
        """;

    public ConverterTests()
    {
        Write("cgs.json", Definition);
        Write("AllCards.json", Cards);
        Write("AllSets.json", """[{ "code": "S1", "name": "First Set" }]""");
        Write("decks/Starter.txt", "\uFEFF### Starter\r\n3 Zebra\r\n2x Pokémon é <ALT>\r\n1 Ant (S2)\r\nAnt (Red)\r\n4 [p]\r\n");
        foreach (var name in new[] { "CardBack", "Banner", "backs/ALT", "sets/S1/z", "sets/S1/p", "sets/S1/r1", "sets/S1/a1", "sets/S2/a2" })
            Image(name);
    }

    public void Dispose() => Directory.Delete(_folder, recursive: true);

    private void Write(string name, string text)
    {
        var path = Path.Combine(_folder, name);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
    }

    private void Image(string name)
    {
        var path = Path.Combine(_folder, name + ".png");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using var bitmap = new SKBitmap(20, 30);
        bitmap.Erase(SKColors.White);
        using var data = bitmap.Encode(SKEncodedImageFormat.Png, 100);
        File.WriteAllBytes(path, data.ToArray());
    }

    private PackReader Convert(int expectedWarnings = 0)
    {
        var game = GameLoader.Load(_folder);
        Assert.Equal(expectedWarnings, game.Warnings.Count);
        return new PackReader(PackWriter.Write(game));
    }

    [Fact]
    public void CardsAreSortedByNameWithOneCardPerBack()
    {
        var pack = Convert();
        Assert.Equal(["a1", "a2", "r1", "p", "p.ALT", "z"], pack.Cards.Select(card => card.Id));
        Assert.Equal([uint.MaxValue, 0u], pack.Cards.Where(card => card.Name == "Pokémon é").Select(card => card.Back));
        Assert.Equal(pack.Cards[3].Image, pack.Cards[4].Image);
        Assert.Equal("ALT", pack.Backs.Single().Id);
        Assert.Equal([4u, 3, 2, 1, 1, 0], pack.Cards.Select(card => card.Order));
    }

    [Theory]
    [InlineData("""["ALT", ""]""", "p:ALT")]
    [InlineData("""["ALT", "ALT"]""", "p:ALT p.ALT:ALT")]
    [InlineData("""["", "ALT", ""]""", "p: p.ALT:ALT")]
    [InlineData("[]", "p:")]
    public void TheFirstBackBelongsToTheCardItself(string backs, string expected)
    {
        Write("AllCards.json", Cards.Replace("""["", "ALT"]""", backs));
        var cards = GameLoader.Load(_folder).Cards.Where(card => card.Card.Name == "Pokémon é");
        Assert.Equal(expected, string.Join(' ', cards.Select(card => $"{card.Card.Id}:{card.BackId}")));
    }

    [Fact]
    public void CardWithAnotherFirstBackIsFoundByItsName()
    {
        Write("AllCards.json", Cards.Replace("""["", "ALT"]""", """["ALT"]"""));
        Write("decks/Starter.txt", "2 Pokémon é\n");
        Assert.Equal([("p", 2u)], Convert().Decks["Starter"].Select(entry => (entry.Card.Id, entry.Count)));
    }

    [Fact]
    public void OldNameForTheBackIsRead()
    {
        Write("AllCards.json", Cards.Replace("\"backs\": [\"\", \"ALT\"]", "\"backFaceId\": \"ALT\""));
        Assert.Equal("ALT", GameLoader.Load(_folder).Cards.Single(card => card.Card.Id == "p").BackId);
    }

    [Fact]
    public void IdsEndAtTheFirstCharacterOfCardIdStop()
    {
        Write("cgs.json", Definition.Replace("\"deckFileTxtId\"", "\"cardIdStop\": \"--\", \"deckFileTxtId\""));
        Write("AllCards.json", Cards.Replace("\"id\": \"z\"", "\"id\": \"z-y--x\""));
        Assert.Contains(GameLoader.Load(_folder).Cards, card => card.Card.Id == "z");
    }

    [Fact]
    public void PropertiesHoldTheTextToShow()
    {
        var pack = Convert();
        string[] Of(string id) => pack.Properties(pack.Cards.Single(card => card.Id == id));
        Assert.Equal(["Fire | Water", "5", "a | b"], Of("z"));
        Assert.Equal(["Water", "-", ""], Of("p.ALT"));
        Assert.Equal("2020-01-01T00:00:00Z", Of("r1")[1]);
    }

    [Fact]
    public void FiltersGetRawValuesAndEnumFlags()
    {
        var pack = Convert();
        string[] Of(string id) => pack.RawProperties(pack.Cards.Single(card => card.Id == id));
        Assert.Equal(["0x3", "5", "a | b"], Of("z"));
        Assert.Equal(["0x2", "", ""], Of("p.ALT"));
        Assert.Equal([("0x1", "Fire", 1), ("0x2", "Water", 2)], pack.Meta["cardProperties"]![0]!["values"]!
            .Select(value => ((string?)value["key"], (string?)value["display"], (int)value["flag"]!)));
        Assert.Null(pack.Meta["cardProperties"]![1]!["values"]);
        Assert.Equal("-", (string?)pack.Meta["cardProperties"]![1]!["displayEmpty"]);
        Assert.True((bool)pack.Meta["cardNameIsUnique"]!);
    }

    [Fact]
    public void PropertiesInsideObjectsAreFlattened()
    {
        Write("cgs.json", """
            { "name": "Test Game", "autoUpdateUrl": "https://example.com/cgs.json",
              "cardProperties": [
                { "name": "stats", "type": "object", "properties": [
                  { "name": "power", "type": "integer", "display": "Power" },
                  { "name": "deep", "type": "object", "properties": [{ "name": "x", "type": "string" }] }] },
                { "name": "faces", "type": "objectList", "properties": [
                  { "name": "text", "type": "string" }, { "name": "colors", "type": "stringList" }] },
                { "name": "rarity", "type": "objectEnum" },
                { "name": "set.rank", "type": "stringEnum" },
                { "name": "cost", "type": "stringList" },
                { "name": "rules", "type": "escapedString" }
              ],
              "enums": [{ "property": "set.rank", "values": { "h": "High" } }] }
            """);
        Write("AllCards.json", """
            [
              { "id": "a", "name": "A", "set": { "rank": "h" }, "stats": { "power": 3, "deep": { "x": "y<br/>z" } },
                "faces": [{ "text": "one", "colors": ["r", "g"] }, { "text": "two" }],
                "rarity": { "id": "rare" }, "cost": "WU", "rules": "a\\b" },
              { "id": "b", "name": "B", "stats": null, "faces": { "text": "not a list" }, "cost": ["10", "2"] }
            ]
            """);
        var pack = Convert(expectedWarnings: 2); // no images
        Assert.Equal(["stats.power", "stats.deep.x", "faces.text", "faces.colors", "rarity", "set.rank", "cost", "rules"],
            pack.Meta["cardProperties"]!.Select(property => (string?)property["name"]));
        Assert.Equal(["Power", "x"], pack.Meta["cardProperties"]!.Take(2).Select(property => (string?)property["display"]));
        Assert.Equal("High", (string?)pack.Meta["cardProperties"]![5]!["values"]![0]!["display"]);
        Assert.Equal(["3", "y\nz", "one | two", "r, g | ", "rare", "High", "W | U", "ab"], pack.Properties(pack.Cards[0]));
        Assert.Equal("h", pack.RawProperties(pack.Cards[0])[5]);
        Assert.Equal(["", "", "", "", "", "", "10 | 2", ""], pack.Properties(pack.Cards[1]));
    }

    private void WriteLanguages() => Write("cgs.json", Definition.Replace("\"enums\":", """
        "localization": { "defaultLocale": "en", "locales": {
          "en": { "inline": { "game": { "name": "Test Game!" } } },
          "de": { "url": "de.json" },
          "fr": { "url": "https://example.com/fr.json" } } },
        "enums":
        """));

    [Fact]
    public void LanguagesHoldWhatTheyTranslate()
    {
        WriteLanguages();
        Write("de.json", """
            { "cardNames": { "Ant": "Ameise" },
              "cards": { "a2": { "name": "Zweite Ameise" }, "z": { "properties": { "tags": "Streifen" } } },
              "properties": { "power": { "display": "Kraft", "displayEmpty": "keine" } },
              "enums": { "kind": { "0x1": "Feuer" } },
              "sets": { "S1": { "name": "Erstes Set" } }, "decks": { "Starter": { "name": "Anfang" } },
              "extraGroups": { "Side": "Nebendeck" } }
            """);
        var pack = Convert(expectedWarnings: 1); // fr was never downloaded
        Assert.Equal(["en", "de"], pack.Meta["languages"]!.Select(language => (string?)language["code"]));
        Assert.Equal("en", (string?)pack.Meta["defaultLocale"]);
        Assert.Equal("Test Game!", (string?)pack.Meta["languages"]![1]!["name"]);

        var (labels, names, properties) = pack.Language("de");
        Assert.Equal((IEnumerable<string?>)["Test Game!", null, null, "Feuer", null, "Kraft", "keine", null, null, null, "Nebendeck"], labels);
        Assert.Equal((IEnumerable<string?>)["Ameise", "Zweite Ameise", null, null, null, null, "Erstes Set", null, "Anfang"], names);
        Assert.Equal((IEnumerable<string?>)["Feuer | Water", null, "Streifen"], properties[pack.Cards.Single(card => card.Id == "z").Row]);
        Assert.Equal((IEnumerable<string?>)[null, "keine", null], properties[pack.Cards.Single(card => card.Id == "a1").Row]);
        Assert.Equal("Ant", pack.Cards[0].Name);
        Assert.All(pack.Language("en").Names, Assert.Null);
    }

    [Fact]
    public void LanguagesDownloadedByCgsAreUsed()
    {
        WriteLanguages();
        Write("de.json", "{}");
        Write("localization/catalogs/k.1.data", """{ "cardNames": { "Ant": "Fourmi" } }""");
        Write("localization/state.json", """
            { "version": 1, "entries": { "k": { "file": "k.1.data", "origin": "https://example.com/fr.json",
              "identity": { "game": "x", "locale": "fr", "source": "https://example.com/fr.json", "target": "", "category": "catalogs" } } } }
            """);
        Assert.Equal("Fourmi", Convert().Language("fr").Names[0]);
    }

    [Fact]
    public void LanguageFilesOutsideTheGameFolderAreNotRead()
    {
        var outside = _folder + ".json";
        File.WriteAllText(outside, """{ "cardNames": { "Ant": "Secret" } }""");
        try
        {
            WriteLanguages();
            File.CreateSymbolicLink(Path.Combine(_folder, "de.json"), outside);
            Assert.Equal(["en"], Convert(expectedWarnings: 2).Meta["languages"]!.Select(language => (string?)language["code"]));
        }
        finally
        {
            File.Delete(outside);
        }
    }

    [Fact]
    public void SetsMissingFromAllSetsAreAdded() =>
        Assert.Equal([("S1", "First Set"), ("S2", "S2")], Convert().Sets);

    [Fact]
    public void DecksResolveToCards() =>
        Assert.Equal([("z", 3u), ("p.ALT", 2u), ("a2", 1u), ("r1", 1u), ("p", 4u)],
            Convert().Decks["Starter"].Select(entry => (entry.Card.Id, entry.Count)));

    [Fact]
    public void MetadataHasTheGameAndItsImages()
    {
        var pack = Convert();
        Assert.Equal("Test Game@example.com", (string?)pack.Meta["id"]);
        Assert.Equal(3, (int)pack.Meta["cardSize"]!["y"]!);
        Assert.Equal(["Starter"], pack.Meta["gameStartDecks"]!.Select(deck => (string?)deck));
        Assert.Equal("id", (string?)pack.Meta["deckFileTxtId"]);
        Assert.Equal("Side", (string?)pack.Meta["extras"]![0]!["group"]);
        Assert.Equal("kind", (string?)pack.Meta["extras"]![0]!["property"]);
        Assert.Equal(0, (int)pack.Meta["images"]!["cardBack"]!);
        Assert.Null(pack.Meta["images"]!["playMat"]);
    }

    [Fact]
    public void MetadataHasWhatTheTableNeeds()
    {
        Write("cgs.json", Definition.Replace("\"enums\":", """
            "cardRotationIdentifier": "power", "gameBoardImageFileType": "png",
            "gameBoardCards": [{ "card": "z", "boards": [
              { "id": "B1", "offsetMin": { "x": 1, "y": 2 }, "size": { "x": 3, "y": 4 } },
              { "id": "Lost", "offsetMin": { "x": 0, "y": 0 }, "size": { "x": 1, "y": 1 } }] }],
            "gameBoardUrls": [{ "id": "B1", "url": "https://example.com/B1.png" }],
            "gamePlayDeckName": "Library",
            "gamePlayDeckPositions": [{ "x": -5, "y": 3 }],
            "gamePlayZones": [{ "type": "horizontal", "name": "Front", "position": { "x": 0, "y": 1 },
              "size": { "x": 10, "y": 4 }, "face": "up", "defaultCardAction": "rotate" }],
            "enums":
            """));
        Image("boards/B1");
        var pack = Convert(expectedWarnings: 1); // Lost has no image
        Assert.Equal("power", (string?)pack.Meta["cardRotationIdentifier"]);
        var board = pack.Meta["gameBoardCards"]![0]!["boards"]!.Single();
        Assert.Equal(("B1", 2, 3), ((string?)board["id"], (int)board["offsetMin"]!["y"]!, (int)board["size"]!["x"]!));
        Assert.Equal(20, pack.Zoom((uint)board["image"]!).Width);
        Assert.Equal("Library", (string?)pack.Meta["gamePlayDeckName"]);
        Assert.Equal(-5, (int)pack.Meta["gamePlayDeckPositions"]![0]!["x"]!);
        var zone = pack.Meta["gamePlayZones"]![0]!;
        Assert.Equal(("horizontal", "up", "rotate"),
            ((string?)zone["type"], (string?)zone["face"], (string?)zone["defaultCardAction"]));
    }

    [Fact]
    public void SameInputGivesSamePack() =>
        Assert.Equal(PackWriter.Write(GameLoader.Load(_folder)), PackWriter.Write(GameLoader.Load(_folder)));

    [Fact]
    public void MissingImageAndUnknownDeckCardAreWarnings()
    {
        File.Delete(Path.Combine(_folder, "sets/S1/z.png"));
        Write("decks/Starter.txt", "1 Zebra\n1 Nobody\n");
        var pack = Convert(expectedWarnings: 2);
        Assert.Equal(uint.MaxValue, pack.Cards.Single(card => card.Id == "z").Image);
        Assert.Single(pack.Decks["Starter"]);
    }

    [Fact]
    public void ImagesOutsideTheGameFolderAreNotRead()
    {
        var outside = _folder + ".png";
        File.WriteAllBytes(outside, []);
        try
        {
            Write("AllCards.json", $$"""[{ "id": "../../../{{Path.GetFileName(_folder)}}", "name": "Zebra", "set": "S1" }]""");
            Write("decks/Starter.txt", "1 Zebra");
            Assert.Equal(uint.MaxValue, Convert(expectedWarnings: 1).Cards.Single().Image);
        }
        finally
        {
            File.Delete(outside);
        }
    }

    [Fact]
    public void UnsupportedFeaturesAndBadInputFailClearly()
    {
        Write("AllCards.json", """[{ "name": "No id" }]""");
        Assert.Contains("card 1", Assert.Throws<ConversionException>(() => GameLoader.Load(_folder)).Message);
        Write("AllCards.json", "[{");
        Assert.Throws<ConversionException>(() => GameLoader.Load(_folder));
        Write("cgs.json", """{ "name": "X", "cardSetsInList": true }""");
        Assert.Contains("cardSetsInList", Assert.Throws<ConversionException>(() => GameLoader.Load(_folder)).Message);
    }

    [Fact]
    public void UnreadableImageNamesTheFile()
    {
        Write("sets/S1/z.png", "not an image");
        Assert.Contains("z.png", Assert.Throws<ConversionException>(() => PackWriter.Write(GameLoader.Load(_folder))).Message);
    }
}
