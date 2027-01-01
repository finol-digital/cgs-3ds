// SPDX-License-Identifier: MIT
using FinolDigital.Cgs.Json;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using static Cgs3ds.Converter.PropertyValues;

namespace Cgs3ds.Converter;

/// <summary>
/// Loads a game from a folder laid out the way CGS stores it: cgs.json, AllCards.json, AllSets.json,
/// decks/, backs/ and sets/&lt;set code&gt;/&lt;card id&gt;.&lt;type&gt;.
/// </summary>
public sealed class GameLoader
{
    private readonly string _folder;
    private readonly CardGame _game;
    private readonly PropertyValues _properties;
    private readonly List<string> _warnings = [];

    private GameLoader(string folder)
    {
        _folder = folder;
        var file = Path.Combine(folder, "cgs.json");
        if (!File.Exists(file))
            throw new ConversionException($"{file} not found");
        try
        {
            _game = JsonConvert.DeserializeObject<CardGame>(File.ReadAllText(file))
                    ?? throw new ConversionException($"{file} is empty");
        }
        catch (JsonException e)
        {
            throw new ConversionException($"{file}: {e.Message}");
        }

        foreach (var definition in _game.Enums)
            definition.InitializeLookups();
        _properties = new PropertyValues(_game);
    }

    public static Game Load(string folder) => new GameLoader(folder).Load();

    private Game Load()
    {
        RejectUnsupported();
        var sets = LoadSets();
        var backs = _game.CardBackFaceImageUrls
            .Select(back => (back.Id, FindImage($"backs/{back.Id}", _game.CardBackImageFileType, $"card back {back.Id}")))
            .ToList();
        var cards = LoadCards(sets, backs.Select(back => back.Id).ToHashSet());
        var decks = LoadDecks(cards);
        var languages = new Localizer(_folder, _game, _warnings).Load(cards, sets, decks.Select(deck => deck.Name));
        return new Game(_game, _properties.Definitions, sets, cards, decks, backs,
            FindImage("CardBack", _game.CardBackImageFileType, "card back"),
            FindImage("Banner", _game.BannerImageFileType, "banner"),
            FindImage("PlayMat", _game.PlayMatImageFileType, _game.PlayMatImageUrl == null ? null : "play mat"),
            LoadBoards(), languages, _warnings);
    }

    private Dictionary<string, string> LoadBoards()
    {
        var boards = new Dictionary<string, string>();
        foreach (var id in _game.GameBoardCards.SelectMany(card => card.Boards ?? []).Select(board => board.Id).Distinct())
            if (FindImage($"boards/{id}", _game.GameBoardImageFileType, $"game board {id}") is { } path)
                boards[id] = path;
        return boards;
    }

    /// <summary>Fails clearly on features that would otherwise give an incomplete pack.</summary>
    private void RejectUnsupported()
    {
        var unsupported = new List<string>();
        if (_game.CardSetIsObject) unsupported.Add("cardSetIsObject");
        if (_game.CardSetsInList) unsupported.Add("cardSetsInList");
        if (_game.CardSetsInListIsCsv) unsupported.Add("cardSetsInListIsCsv");
        if (_game.AllCardsUrlPageCount > 1) unsupported.Add("allCardsUrlPageCount");
        if (_game.AllCardsUrlPageCountIdentifier.Length > 0) unsupported.Add("allCardsUrlPageCountIdentifier");
        if (_game.CardNameBackIdentifier.Length > 0) unsupported.Add("cardNameBackIdentifier");
        if (_game.DeckFileType != DeckFileType.Txt) unsupported.Add($"deckFileType {_game.DeckFileType}");
        if (unsupported.Count > 0)
            throw new ConversionException($"{_game.Name} uses features the converter does not support yet: "
                                          + string.Join(", ", unsupported));
    }

    private List<Set> LoadSets()
    {
        var sets = new List<Set>();
        foreach (var (token, _) in ReadObjects("AllSets.json", _game.SetDataIdentifier, required: false))
        {
            var code = Text(token[_game.SetCodeIdentifier]);
            if (code.Length == 0)
                code = _game.SetCodeDefault;
            var name = Text(token[_game.SetNameIdentifier]);
            if (sets.All(set => set.Code != code))
                sets.Add(new Set(code, name.Length > 0 ? name : code));
            if (token[_game.SetCardsIdentifier] != null || token[_game.SetCardsUrlIdentifier] != null)
                _warnings.Add($"set {code}: cards listed inside AllSets.json are not supported and were skipped");
        }

        if (sets.FirstOrDefault(set => set.Code == _game.SetCodeDefault) is { } defaultSet)
            defaultSet.Name = _game.SetNameDefault;
        return sets;
    }

    private List<GameCard> LoadCards(List<Set> sets, HashSet<string> backIds)
    {
        var cards = new List<GameCard>();
        var ids = new HashSet<string>();
        foreach (var (token, row) in ReadObjects("AllCards.json", _game.CardDataIdentifier, required: true))
        {
            var id = Text(token[_game.CardIdIdentifier]);
            // As in CGS, only the first character counts.
            if (_game.CardIdStop.Length > 0 && id.IndexOf(_game.CardIdStop[0]) is > 0 and var stop)
                id = id[..stop];
            if (id.Length == 0)
                throw new ConversionException($"AllCards.json: card {row + 1} has no \"{_game.CardIdIdentifier}\"");

            var setCode = Text(token[_game.CardSetIdentifier]);
            if (setCode.Length == 0)
                setCode = _game.SetCodeDefault;
            if (sets.All(set => set.Code != setCode))
            {
                var setName = Text(token[_game.CardSetNameIdentifier]);
                sets.Add(new Set(setCode, setName.Length > 0 ? setName : setCode));
            }

            var name = Text(token[_game.CardNameIdentifier]);
            var properties = _properties.Read(token);
            var image = FindImage($"sets/{setCode}/{id}", _game.CardImageFileType, $"card {id}");

            // A card listing several backs is one card per back: "<id>" for the first one, and "<id>.<back>"
            // for the others. As in CGS, the default back, which is listed as "", counts only if it is the first.
            var backs = token["backs"] is { } listed
                ? (listed as JArray)?.Select(Text).ToList() ?? []
                : [Text(token["backFaceId"])];
            foreach (var unknown in backs.Where(back => back.Length > 0 && !backIds.Contains(back)).Distinct())
                _warnings.Add($"card {id}: unknown card back {unknown} was skipped");
            var first = backs.Count > 0 ? backs[0] : "";
            var others = backs.Skip(1).Where(backIds.Contains).Distinct().Select(back => (Id: $"{id}.{back}", Back: back));
            foreach (var (cardId, back) in others.Prepend((Id: id, Back: backIds.Contains(first) ? first : "")))
            {
                if (!ids.Add(cardId))
                {
                    _warnings.Add($"card {cardId}: duplicate id was skipped");
                    continue;
                }

                cards.Add(new GameCard(new Card(_game, cardId, name, setCode, properties, false, false, back),
                    row, back, image));
            }
        }

        if (cards.Count == 0)
            throw new ConversionException("AllCards.json has no cards");
        return cards;
    }

    private List<GameDeck> LoadDecks(List<GameCard> cards)
    {
        var parser = new DeckParser(cards);
        var decks = new List<GameDeck>();
        foreach (var name in _game.DeckUrls.Concat(_game.GameStartDecks).Select(deck => deck.Name).Distinct())
        {
            var path = Path.Combine(_folder, "decks", name + ".txt");
            if (!File.Exists(path))
                _warnings.Add($"deck {name}: {path} not found");
            else
                decks.Add(new GameDeck(name, parser.Parse(name, File.ReadAllText(path), _warnings)));
        }

        return decks;
    }

    private IEnumerable<(JObject Token, int Index)> ReadObjects(string fileName, string dataIdentifier, bool required)
    {
        var path = Path.Combine(_folder, fileName);
        if (!File.Exists(path))
            return required ? throw new ConversionException($"{path} not found") : [];
        try
        {
            // Keep date-like strings exactly as written.
            using var reader = new JsonTextReader(new StreamReader(path)) { DateParseHandling = DateParseHandling.None };
            var root = JToken.ReadFrom(reader);
            var data = dataIdentifier.Length > 0 ? root.SelectToken(dataIdentifier) : root;
            return data switch
            {
                JArray array => array.OfType<JObject>().Select((token, index) => (token, index)).ToList(),
                JObject map => map.PropertyValues().OfType<JObject>().Select((token, index) => (token, index)).ToList(),
                _ => throw new ConversionException($"{path}: no list of objects found")
            };
        }
        catch (JsonException e)
        {
            throw new ConversionException($"{path}: {e.Message}");
        }
    }

    /// <param name="description">Names the image in a warning if it is missing; null to not warn.</param>
    private string? FindImage(string relativePath, string fileType, string? description)
    {
        var path = Path.GetFullPath(Path.Combine(_folder, $"{relativePath}.{fileType}"));
        // Ids come from the game's data, so they must not lead outside its folder.
        if (path.StartsWith(Path.GetFullPath(_folder) + Path.DirectorySeparatorChar) && File.Exists(path))
            return path;
        if (description != null)
            _warnings.Add($"{description}: image {relativePath}.{fileType} not found");
        return null;
    }
}
