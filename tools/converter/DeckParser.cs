// SPDX-License-Identifier: MIT
using System.Globalization;
using System.Text.RegularExpressions;

namespace Cgs3ds.Converter;

/// <summary>
/// Reads txt decks, one card per line: &lt;quantity&gt; [&lt;id&gt;] &lt;name&gt; (&lt;set code&gt;) &lt;&lt;back id&gt;&gt;.
/// All but the name (or id) are optional. Lines starting with # are comments.
/// </summary>
public sealed partial class DeckParser(IReadOnlyList<GameCard> cards)
{
    private readonly ILookup<string, GameCard> _byName = cards.ToLookup(card => card.Card.Name);
    private readonly ILookup<string, GameCard> _byId = cards.ToLookup(card => card.Card.Id);

    [GeneratedRegex(@"^(?:(?<count>\d+)x?\s+)?(?:\[(?<id>[^\]]+)\]\s*)?(?<name>.*?)(?:\s*\((?<set>[^()]+)\))?(?:\s*<(?<back>[^<>]*)>)?$")]
    private static partial Regex Line();

    public List<(GameCard Card, int Count)> Parse(string deckName, string text, List<string> warnings)
    {
        var result = new List<(GameCard, int)>();
        foreach (var line in text.Split('\n').Select(line => line.Trim('\uFEFF', ' ', '\t', '\r')))
        {
            if (line.Length == 0 || line.StartsWith('#'))
                continue;

            // As in CGS, a number at the start is a count even if there is a card with the whole line as its name.
            var count = 1;
            var match = Line().Match(line);
            if (match.Groups["count"].Success && !int.TryParse(match.Groups["count"].Value, NumberStyles.None,
                    CultureInfo.InvariantCulture, out count))
                count = 0;
            string id = match.Groups["id"].Value, name = match.Groups["name"].Value;
            string set = match.Groups["set"].Value, back = match.Groups["back"].Value;
            var card = Find(id, name, set, back);
            if (card == null && set.Length > 0)
                card = Find(id, $"{name} ({set})", "", back);
            if (card == null && Find("", line, "", "") is { } whole) // such as "7 Wonders"
                (card, count) = (whole, 1);

            if (card == null || count is < 1 or > ushort.MaxValue)
                warnings.Add($"deck {deckName}: no match for \"{line}\"");
            else
                result.Add((card, count));
        }

        return result;
    }

    private GameCard? Find(string id, string name, string set, string back)
    {
        if (id.Length > 0)
            return (back.Length > 0 ? _byId[$"{id}.{back}"].FirstOrDefault() : null) ?? _byId[id].FirstOrDefault();
        return _byName[name].FirstOrDefault(card =>
            (back.Length == 0 || card.BackId == back) && (set.Length == 0 || card.Card.SetCode == set));
    }
}
