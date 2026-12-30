// SPDX-License-Identifier: MIT
using System.Text;
using Newtonsoft.Json.Linq;

namespace Cgs3ds.Converter.Tests;

/// <summary>Reads packs by following docs/PACK_FORMAT.md, sharing no code with the writer.</summary>
public sealed class PackReader
{
    public sealed record CardRecord(string Id, string Name, uint Set, uint Back, uint Image, uint Row, uint Order);

    private readonly byte[] _file;
    private readonly Dictionary<string, (int Offset, int Length, int Count)> _sections = [];

    public PackReader(byte[] file)
    {
        _file = file;
        Assert.Equal("CGSP", Encoding.ASCII.GetString(file, 0, 4));
        Assert.Equal(1, BitConverter.ToUInt16(file, 4));
        Assert.Equal((uint)file.Length, U32(8));
        Assert.Equal(System.Security.Cryptography.SHA256.HashData(file.AsSpan(48)), file[16..48]);
        for (var i = 0; i < BitConverter.ToUInt16(file, 6); i++)
        {
            var entry = 48 + i * 16;
            var section = ((int)U32(entry + 4), (int)U32(entry + 8), (int)U32(entry + 12));
            Assert.Equal(0, section.Item1 % 16);
            Assert.True(section.Item1 + section.Item2 <= file.Length);
            _sections[Encoding.ASCII.GetString(file, entry, 4)] = section;
        }

        Meta = JObject.Parse(Encoding.UTF8.GetString(file, _sections["META"].Offset, _sections["META"].Length));
        Cards = Records("CARD", 7).Select(r => new CardRecord(Str(r[0]), Str(r[1]), r[2], r[3], r[4], r[5], r[6])).ToList();
    }

    public JObject Meta { get; }
    public List<CardRecord> Cards { get; }
    public List<(string Code, string Name)> Sets => Records("SETS", 2).Select(r => (Str(r[0]), Str(r[1]))).ToList();
    public List<(string Id, uint Image)> Backs => Records("BACK", 2).Select(r => (Str(r[0]), r[1])).ToList();
    public int ImageCount => _sections["IMGS"].Count;

    public string[] Properties(CardRecord card) =>
        Records("PROP", Meta["cardProperties"]!.Count())[(int)card.Row].Select(Str).ToArray();

    /// <summary>The strings of a language in the order of docs/PACK_FORMAT.md, null where not translated.</summary>
    public (string?[] Labels, string?[] Names, string?[][] Properties) Language(string code)
    {
        var language = Records("LANG", 5).Single(record => Str(record[0]) == code);
        int width = Meta["cardProperties"]!.Count(), labels = (int)language[2], rows = _sections["PROP"].Count;
        var names = Cards.Count + Sets.Count + _sections["DECK"].Count;
        var all = Enumerable.Range(0, labels + names + rows * width).Select(i =>
        {
            var offset = U32(_sections["LIDX"].Offset + (int)language[1] + i * 4);
            if (offset == uint.MaxValue)
                return null;
            Assert.True(offset < language[4]);
            var start = _sections["LSTR"].Offset + (int)(language[3] + offset);
            return Encoding.UTF8.GetString(_file, start, Array.IndexOf(_file, (byte)0, start) - start);
        }).ToArray();
        return (all[..labels], all[labels..(labels + names)], all[(labels + names)..].Chunk(Math.Max(width, 1)).ToArray());
    }

    public string[] RawProperties(CardRecord card) =>
        Records("PRAW", Meta["cardProperties"]!.Count())[(int)card.Row].Select(Str).ToArray();

    public Dictionary<string, List<(CardRecord Card, uint Count)>> Decks
    {
        get
        {
            var cards = Records("DCRD", 2);
            return Records("DECK", 3).ToDictionary(deck => Str(deck[0]), deck => cards
                .GetRange((int)deck[1], (int)deck[2]).Select(card => (Cards[(int)card[0]], card[1])).ToList());
        }
    }

    public DecodedTexture Thumbnail(uint image) => Texture("THMB", image, 0);
    public DecodedTexture Zoom(uint image) => Texture("ZOOM", image, 2);

    private DecodedTexture Texture(string section, uint image, int field)
    {
        var record = Records("IMGS", 4)[(int)image];
        return DecodedTexture.Decode(_file.AsSpan(_sections[section].Offset + (int)record[field], (int)record[field + 1]));
    }

    private uint U32(int offset) => BitConverter.ToUInt32(_file, offset);

    private string Str(uint offset)
    {
        var start = _sections["STRS"].Offset + (int)offset;
        return Encoding.UTF8.GetString(_file, start, Array.IndexOf(_file, (byte)0, start) - start);
    }

    private List<uint[]> Records(string tag, int fields)
    {
        var (offset, length, count) = _sections[tag];
        Assert.Equal(count * fields * 4, length);
        return Enumerable.Range(0, count).Select(i =>
            Enumerable.Range(0, fields).Select(f => U32(offset + (i * fields + f) * 4)).ToArray()).ToList();
    }
}
