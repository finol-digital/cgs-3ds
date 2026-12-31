// SPDX-License-Identifier: MIT

using System.Numerics;
using System.Text.Json;

namespace Cgs3ds.Bridge;

/// <summary>Reads what the bridge has to know from the file of a game. It gets that as CGS does, by its address.</summary>
public static class GameFile
{
    /// <summary>The boards in the order that CTP counts them in, or none if there is no way to know.</summary>
    public static async Task<IReadOnlyList<GameBoard>> ReadBoards(HttpClient http, string url)
    {
        if (!Uri.TryCreate(url, UriKind.Absolute, out var address) || address.Scheme is not ("https" or "http"))
            return [];
        try
        {
            return ReadBoards(await http.GetStringAsync(address));
        }
        catch (Exception e) when (e is HttpRequestException or TaskCanceledException or JsonException
                                      or InvalidOperationException)
        {
            return [];
        }
    }

    public static IReadOnlyList<GameBoard> ReadBoards(string json)
    {
        var options = new JsonDocumentOptions { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip };
        using var game = JsonDocument.Parse(json, options);
        var boards = new List<GameBoard>();
        if (!game.RootElement.TryGetProperty("gameBoardCards", out var cards))
            return boards;
        foreach (var card in cards.EnumerateArray())
            if (card.TryGetProperty("boards", out var list))
                foreach (var board in list.EnumerateArray())
                {
                    var size = ReadVector(board, "size");
                    if (size is { X: > 0, Y: > 0 } && boards.Count < 32)
                        boards.Add(new GameBoard(boards.Count, board.GetProperty("id").GetString() ?? "",
                            ReadVector(board, "offsetMin"), size));
                }

        return boards;
    }

    private static Vector2 ReadVector(JsonElement board, string name) => !board.TryGetProperty(name, out var vector)
        ? default
        : new Vector2(ReadNumber(vector, "x"), ReadNumber(vector, "y"));

    private static float ReadNumber(JsonElement vector, string name) =>
        vector.TryGetProperty(name, out var number) ? number.GetSingle() : 0;
}
