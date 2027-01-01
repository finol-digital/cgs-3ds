// SPDX-License-Identifier: MIT
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using FinolDigital.Cgs.Json;
using Newtonsoft.Json;
using Newtonsoft.Json.Converters;
using Newtonsoft.Json.Serialization;

namespace Cgs3ds.Converter;

/// <summary>Writes a game as a pack. The layout is documented in docs/PACK_FORMAT.md.</summary>
public static class PackWriter
{
    public const ushort Version = 1;
    public const uint None = uint.MaxValue;

    private const int Alignment = 16;
    private const int HashOffset = 16;
    private const int HeaderSize = 48;
    private const int SectionSize = 16;

    // Images fit a box given by its short and long side.
    private static readonly (int Short, int Long) Thumbnail = (64, 128);
    private static readonly (int Short, int Long) Zoom = (256, 512);

    public static byte[] Write(Game game)
    {
        var strings = new StringTable();
        var images = new ImageTable();

        // Special images first, so the ones every screen needs sit together.
        var cardBack = images.Add(game.CardBackPath);
        var banner = images.Add(game.BannerPath);
        var playMat = images.Add(game.PlayMatPath);
        var boards = game.Boards.ToDictionary(board => board.Key, board => images.Add(board.Value));

        var backs = new Section("BACK");
        foreach (var (id, path) in game.Backs)
            backs.Record(strings.Add(id), images.Add(path));

        var sets = new Section("SETS");
        foreach (var set in game.Sets)
            sets.Record(strings.Add(set.Code), strings.Add(set.Name));

        var cards = new Section("CARD");
        var properties = new Section("PROP");
        var rawProperties = new Section("PRAW");
        var propertyRows = new Dictionary<int, uint>();
        var cardIndexes = new Dictionary<GameCard, uint>(ReferenceEqualityComparer.Instance);
        var setIndexes = game.Sets.Select((set, index) => (set.Code, index)).ToDictionary(x => x.Code, x => (uint)x.index);
        var backIndexes = game.Backs.Select((back, index) => (back.Id, index)).ToDictionary(x => x.Id, x => (uint)x.index);
        var sorted = game.Cards
                     .OrderBy(card => card.Card.Name, StringComparer.OrdinalIgnoreCase)
                     .ThenBy(card => card.Card.SetCode, StringComparer.Ordinal)
                     .ThenBy(card => card.Card.Id, StringComparer.Ordinal).ToList();
        foreach (var card in sorted)
        {
            if (!propertyRows.TryGetValue(card.Row, out var row))
            {
                propertyRows[card.Row] = row = (uint)propertyRows.Count;
                properties.Record(game.Properties
                    .Select(property => strings.Add(card.Card.GetPropertyValueString(property.Path))).ToArray());
                var values = card.Card.CloneProperties();
                rawProperties.Record(game.Properties
                    .Select(property => strings.Add(values[property.Path].Value)).ToArray());
            }

            cardIndexes[card] = (uint)cards.Count;
            cards.Record(strings.Add(card.Card.Id), strings.Add(card.Card.Name), setIndexes[card.Card.SetCode],
                card.BackId.Length > 0 ? backIndexes[card.BackId] : None, images.Add(card.ImagePath), row,
                (uint)card.Row);
        }

        var decks = new Section("DECK");
        var deckCards = new Section("DCRD");
        foreach (var deck in game.Decks)
        {
            decks.Record(strings.Add(deck.Name), (uint)deckCards.Count, (uint)deck.Cards.Count);
            foreach (var (card, count) in deck.Cards)
                deckCards.Record(cardIndexes[card], (uint)count);
        }

        var meta = new Section("META");
        meta.Bytes(Encoding.UTF8.GetBytes(Metadata(game, cardBack, banner, playMat, boards)));
        var (index, thumbnails, zooms) = images.Build();
        var (languages, languageIndexes, languageStrings) = Languages(game, sorted, strings);
        var text = new Section("STRS");
        text.Bytes(strings.ToArray());

        return Assemble([meta, text, sets, backs, cards, properties, rawProperties, decks, deckCards, languages, languageIndexes,
            languageStrings, index, thumbnails, zooms]);
    }

    /// <summary>
    /// For each language, what is not the same as in the rest of the pack. Each has its own strings, so that a
    /// console needs to load only one language.
    /// </summary>
    private static (Section Languages, Section Indexes, Section Strings) Languages(Game game, List<GameCard> cards,
        StringTable strings)
    {
        Section languages = new("LANG"), indexes = new("LIDX"), texts = new("LSTR");
        var rows = cards.DistinctBy(card => card.Row).ToList(); // in the order of PROP
        foreach (var (code, to) in game.Languages)
        {
            var own = new StringTable();
            uint Add(string canonical, string translated) => canonical == translated ? None : own.Add(translated);
            var index = new List<uint> { Add(game.Definition.Name, to.GameName) };
            foreach (var (path, property) in game.Properties)
            {
                var label = Label(property);
                index.Add(Add(label, to.PropertyLabel(path, label)));
                index.Add(Add(property.DisplayEmpty, to.EmptyLabel(path, property.DisplayEmpty)));
                if (Enum(game, path) is { } definition)
                    index.AddRange(definition.Values.Select(value =>
                        Add(value.Value, to.EnumLabel(path, value.Key, value.Value))));
            }

            // Added later, so clients must not rely on them being there.
            var play = game.Definition;
            index.Add(Add(play.GamePlayDeckName, to.GamePlayDeckName(play.GamePlayDeckName)));
            index.AddRange(play.GamePlayZones.Select(zone => Add(zone.Name ?? "", to.ZoneName(zone.Name ?? ""))));
            index.AddRange(play.Extras.Select(extra => Add(extra.Group ?? "", to.ExtraGroupName(extra.Group ?? ""))));

            var labels = (uint)index.Count;
            index.AddRange(cards.Select(card => Add(card.Card.Name, to.CardName(card.Card))));
            index.AddRange(game.Sets.Select(set => Add(set.Name, to.SetName(set))));
            index.AddRange(game.Decks.Select(deck => Add(deck.Name, to.DeckName(deck.Name, true))));
            foreach (var card in rows)
                index.AddRange(game.Properties.Select(property => Add(
                    card.Card.GetPropertyValueString(property.Path), to.PropertyValue(card.Card, property.Path))));

            var text = own.ToArray();
            languages.Record(strings.Add(code), (uint)indexes.Length, labels, texts.Bytes(text), (uint)text.Length);
            indexes.Record(index.ToArray());
        }

        return (languages, indexes, texts);
    }

    private static string Label(PropertyDef property) =>
        property.Display.Length > 0 ? property.Display : property.Name;

    private static EnumDef? Enum(Game game, string path) =>
        game.Definition.Enums.FirstOrDefault(definition => definition.Property == path);

    private static string Metadata(Game game, uint cardBack, uint banner, uint playMat,
        Dictionary<string, uint> boards)
    {
        static int? Image(uint index) => index == None ? null : (int)index;
        var g = game.Definition;
        return JsonConvert.SerializeObject(new
        {
            g.Id,
            g.Name,
            g.Copyright,
            RulesUrl = g.RulesUrl?.OriginalString,
            g.CardSize,
            g.CardPrimaryProperty,
            CardProperties = game.Properties.Select(property => new
            {
                Name = property.Path,
                Display = Label(property.Definition),
                property.Definition.Type,
                DisplayEmpty = property.Definition.DisplayEmpty.Length > 0 ? property.Definition.DisplayEmpty : null,
                DisplayEmptyFirst = property.Definition.DisplayEmptyFirst ? true : (bool?)null,
                Values = EnumValues(game, property.Path)
            }),
            AutoUpdateUrl = g.AutoUpdateUrl is { IsAbsoluteUri: true } url ? url.AbsoluteUri : null,
            g.CardNameIsUnique,
            g.CardRotationDefault,
            CardRotationIdentifier = g.CardRotationIdentifier is { Length: > 0 } identifier ? identifier : null,
            g.DeckFileTxtId,
            g.DeckSharePreference,
            g.DeckPlayCards,
            Extras = g.Extras.Count > 0 ? g.Extras : null,
            GameBoardCards = boards.Count == 0 ? null : g.GameBoardCards.Select(card => new
            {
                card.Card,
                Boards = (card.Boards ?? []).Where(board => boards.ContainsKey(board.Id))
                    .Select(board => new { board.Id, board.OffsetMin, board.Size, Image = boards[board.Id] })
            }),
            g.GameCardRotationDegrees,
            g.GameDefaultCardAction,
            g.GamePlayDeckName,
            g.GamePlayDeckPositions,
            g.GamePlayPlayerRotations,
            g.GamePlayZones,
            GameStartDecks = g.GameStartDecks.Select(deck => deck.Name),
            g.GameStartHandCount,
            g.GameStartPointsCount,
            g.PlayMatSize,
            g.PlayMatGridCellSize,
            g.Localization?.DefaultLocale,
            Languages = game.Languages.Select(language => new { language.Code, Name = language.Texts.GameName }),
            Images = new { CardBack = Image(cardBack), Banner = Image(banner), PlayMat = Image(playMat) }
        }, new JsonSerializerSettings
        {
            ContractResolver = new CamelCasePropertyNamesContractResolver(),
            Converters = { new StringEnumConverter() },
            NullValueHandling = NullValueHandling.Ignore
        });
    }

    /// <summary>What an enum property can be, with the bit that filters use for each. Null for others.</summary>
    private static object? EnumValues(Game game, string path) => Enum(game, path) is not { } definition
        ? null
        : definition.Values.Select(value => new
        {
            value.Key, Display = value.Value, Flag = definition.Lookups.GetValueOrDefault(value.Key)
        });

    private static byte[] Assemble(Section[] sections)
    {
        long size = Align(HeaderSize + SectionSize * sections.Length);
        var offsets = new long[sections.Length];
        for (var i = 0; i < sections.Length; i++)
        {
            offsets[i] = size;
            size = Align(size + sections[i].Length);
        }

        if (size > Array.MaxLength)
            throw new ConversionException("the pack would be larger than 2 GB, which is not supported yet");

        var file = new byte[size];
        "CGSP"u8.CopyTo(file);
        BinaryPrimitives.WriteUInt16LittleEndian(file.AsSpan(4), Version);
        BinaryPrimitives.WriteUInt16LittleEndian(file.AsSpan(6), (ushort)sections.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(file.AsSpan(8), (uint)size);
        for (var i = 0; i < sections.Length; i++)
        {
            var entry = file.AsSpan(HeaderSize + i * SectionSize);
            Encoding.ASCII.GetBytes(sections[i].Tag, entry);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[4..], (uint)offsets[i]);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[8..], (uint)sections[i].Length);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[12..], (uint)sections[i].Count);
            sections[i].CopyTo(file, (int)offsets[i]);
        }

        SHA256.HashData(file.AsSpan(HeaderSize), file.AsSpan(HashOffset));
        return file;
    }

    private static long Align(long value) => (value + Alignment - 1) / Alignment * Alignment;

    private sealed class Section(string tag)
    {
        private readonly MemoryStream _data = new();
        public string Tag => tag;
        public int Count { get; private set; }
        public long Length => _data.Length;

        public void Record(params uint[] fields)
        {
            Span<byte> buffer = stackalloc byte[4];
            foreach (var field in fields)
            {
                BinaryPrimitives.WriteUInt32LittleEndian(buffer, field);
                _data.Write(buffer);
            }

            Count++;
        }

        /// <summary>Appends raw data, padded to 4 bytes, and returns where it starts.</summary>
        public uint Bytes(byte[] data)
        {
            var start = (uint)_data.Length;
            _data.Write(data);
            while (_data.Length % 4 != 0)
                _data.WriteByte(0);
            Count++;
            return start;
        }

        public void CopyTo(byte[] file, int offset) =>
            _data.GetBuffer().AsSpan(0, (int)_data.Length).CopyTo(file.AsSpan(offset));
    }

    /// <summary>NUL-terminated UTF-8 strings, each stored once. Offset 0 is the empty string.</summary>
    private sealed class StringTable
    {
        private readonly MemoryStream _data = new();
        private readonly Dictionary<string, uint> _offsets = [];

        public StringTable() => Add("");

        public uint Add(string text)
        {
            if (_offsets.TryGetValue(text, out var offset))
                return offset;
            _offsets[text] = offset = (uint)_data.Length;
            _data.Write(Encoding.UTF8.GetBytes(text.Replace("\0", "")));
            _data.WriteByte(0);
            return offset;
        }

        public byte[] ToArray() => _data.ToArray();
    }

    /// <summary>Collects images by path, so cards that differ only in their back share one.</summary>
    private sealed class ImageTable
    {
        private readonly List<string> _paths = [];
        private readonly Dictionary<string, uint> _indexes = [];

        public uint Add(string? path)
        {
            if (path == null)
                return None;
            if (_indexes.TryGetValue(path, out var index))
                return index;
            _indexes[path] = index = (uint)_paths.Count;
            _paths.Add(path);
            return index;
        }

        public (Section Index, Section Thumbnails, Section Zooms) Build()
        {
            var encoded = new (byte[] Thumbnail, byte[] Zoom)[_paths.Count];
            try
            {
                Parallel.For(0, _paths.Count, i =>
                {
                    try
                    {
                        var image = Bitmap.Decode(File.ReadAllBytes(_paths[i]));
                        encoded[i] = (T3x.Encode(image.Fit(Thumbnail.Short, Thumbnail.Long)),
                            T3x.Encode(image.Fit(Zoom.Short, Zoom.Long)));
                    }
                    catch (ConversionException e)
                    {
                        throw new ConversionException($"{_paths[i]}: {e.Message}");
                    }
                });
            }
            catch (AggregateException e) when (e.InnerExceptions.OfType<ConversionException>().FirstOrDefault() is { } first)
            {
                throw first;
            }

            Section index = new("IMGS"), thumbnails = new("THMB"), zooms = new("ZOOM");
            foreach (var (thumbnail, zoom) in encoded)
                index.Record(thumbnails.Bytes(thumbnail), (uint)thumbnail.Length, zooms.Bytes(zoom), (uint)zoom.Length);
            return (index, thumbnails, zooms);
        }
    }
}
