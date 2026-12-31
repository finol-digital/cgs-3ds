// SPDX-License-Identifier: MIT
using FinolDigital.Cgs.Json;

namespace Cgs3ds.Converter;

/// <summary>A problem with the input that the user can act on.</summary>
public sealed class ConversionException(string message) : Exception(message);

/// <param name="Row">Position in AllCards.json. Cards that differ only in their back share it.</param>
/// <param name="BackId">The card back's id, or empty for the game's default back.</param>
/// <param name="ImagePath">The card's image file, or null if it is missing.</param>
public sealed record GameCard(Card Card, int Row, string BackId, string? ImagePath);

public sealed record GameDeck(string Name, IReadOnlyList<(GameCard Card, int Count)> Cards);

/// <param name="Boards">The image file of each game board that has one, by the board's id.</param>
public sealed record Game(
    CardGame Definition,
    IReadOnlyList<(string Path, PropertyDef Definition)> Properties,
    IReadOnlyList<Set> Sets,
    IReadOnlyList<GameCard> Cards,
    IReadOnlyList<GameDeck> Decks,
    IReadOnlyList<(string Id, string? ImagePath)> Backs,
    string? CardBackPath,
    string? BannerPath,
    string? PlayMatPath,
    IReadOnlyDictionary<string, string> Boards,
    IReadOnlyList<(string Code, LocalizationContext Texts)> Languages,
    IReadOnlyList<string> Warnings);
