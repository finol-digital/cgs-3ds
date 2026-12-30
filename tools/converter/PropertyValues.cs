// SPDX-License-Identifier: MIT
using System.Text.RegularExpressions;
using FinolDigital.Cgs.Json;
using Newtonsoft.Json.Linq;

namespace Cgs3ds.Converter;

/// <summary>
/// Reads the properties of cards. Those inside objects become properties of their own, named by their
/// path: <c>stats.attack</c>, or <c>faces[].text</c> for lists, whose values are joined.
/// </summary>
public sealed partial class PropertyValues(CardGame game)
{
    /// <summary>All properties that hold a value, in order.</summary>
    public IReadOnlyList<(string Path, PropertyDef Definition)> Definitions { get; } =
        Flatten(game.CardProperties, "").ToList();

    public Dictionary<string, PropertyDefValuePair> Read(JObject card)
    {
        var values = new Dictionary<string, string>();
        foreach (var property in game.CardProperties)
            Read(card, property, property.Name, values);
        return Definitions.DistinctBy(property => property.Path).ToDictionary(property => property.Path,
            property => new PropertyDefValuePair
            {
                Def = property.Definition, Value = values.GetValueOrDefault(property.Path, "")
            });
    }

    /// <summary>A plain value as text, or empty if there is none.</summary>
    public static string Text(JToken? token) => token is JValue { Value: not null } value
        ? LineBreak().Replace(value.ToString(System.Globalization.CultureInfo.InvariantCulture), "\n")
        : "";

    [GeneratedRegex(@"\[br\]|<br\s*/?>", RegexOptions.IgnoreCase)]
    private static partial Regex LineBreak();

    private static IEnumerable<(string, PropertyDef)> Flatten(IEnumerable<PropertyDef> properties, string parent) =>
        properties.SelectMany(property => IsObject(property)
            ? Flatten(property.Properties, parent + property.Name + PropertyDef.ObjectDelimiter)
            : [(parent + property.Name, property)]);

    private static bool IsObject(PropertyDef property) =>
        property.Type is PropertyType.Object or PropertyType.ObjectList;

    private void Read(JToken? owner, PropertyDef property, string path, Dictionary<string, string> values)
    {
        var name = property.FrontName.Length > 0 ? property.FrontName : property.Name;
        if (!IsObject(property))
        {
            values[path] = Value(owner, name, property);
            return;
        }

        string PathOf(PropertyDef child) => path + PropertyDef.ObjectDelimiter + child.Name;
        if (property.Type == PropertyType.Object)
        {
            foreach (var child in property.Properties)
                Read(Member(owner, name), child, PathOf(child), values);
            return;
        }

        var items = new List<Dictionary<string, string>>();
        foreach (var item in Member(owner, name.Replace("[]", "")) as JArray ?? [])
        {
            var found = new Dictionary<string, string>();
            foreach (var child in property.Properties)
                Read(item, child, PathOf(child), found);
            items.Add(found);
        }

        foreach (var key in items.SelectMany(item => item.Keys).Distinct())
            values[key] = Join(items.Select(item =>
                item.GetValueOrDefault(key, "").Replace(EnumDef.Delimiter, ", ")));
    }

    private string Value(JToken? owner, string name, PropertyDef property)
    {
        switch (property.Type)
        {
            case PropertyType.ObjectEnum:
                return Text(Member(Member(owner, name), game.CardPropertyIdentifier));
            case PropertyType.ObjectEnumList:
                return Join((Member(owner, name) as JArray ?? [])
                    .Select(item => Text(Member(item, game.CardPropertyIdentifier))));
            case PropertyType.StringList or PropertyType.StringEnumList:
                var list = Member(owner, name);
                if (property.Delimiter.Length > 0)
                    return Join(Text(list).Split(property.Delimiter, StringSplitOptions.RemoveEmptyEntries));
                // Text instead of a list is a list of characters.
                return Join(list is JArray array ? array.Select(Text) : Text(list).Select(c => c.ToString()));
            case PropertyType.EscapedString:
                return Text(Member(owner, name)).Replace(PropertyDef.EscapeCharacter, "");
            default:
                var steps = name.Split('.', StringSplitOptions.RemoveEmptyEntries);
                foreach (var step in steps.SkipLast(1))
                    owner = step.EndsWith("[]") ? (Member(owner, step[..^2]) as JArray)?.FirstOrDefault() : Member(owner, step);
                return steps.Length > 0 ? Text(Member(owner, steps[^1])) : "";
        }
    }

    private static JToken? Member(JToken? owner, string name) => (owner as JObject)?[name];

    /// <summary>As CGS does it, empty values at the start leave no trace.</summary>
    private static string Join(IEnumerable<string> values) =>
        values.Aggregate("", (joined, value) => joined.Length > 0 ? joined + EnumDef.Delimiter + value : value);
}
