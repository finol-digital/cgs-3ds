// SPDX-License-Identifier: MIT
//
// The services of Unity through which CGS players find each other on the Internet: rooms (Lobby) and the relay
// that carries their games (Relay). These are the public web interfaces, https://services.docs.unity.com.

using System.Net;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace Cgs3ds.Bridge;

/// <summary>Something that the user should know, and can perhaps change.</summary>
public sealed class BridgeException(string message) : Exception(message);

public sealed record Room(string Id, string Name, int Players, int MaxPlayers, bool HasPassword, string? RelayCode);

public sealed class UnityServices(HttpClient http)
{
    /// <summary>CGS at Unity. It is in every copy of CGS, and no secret.</summary>
    public const string ProjectId = "34c381fc-425a-4e1d-9bee-3a2099636519";

    private const string SignIn = "https://player-auth.services.api.unity.com/v1/authentication/anonymous",
        Lobby = "https://lobby.services.api.unity.com/v1", Relay = "https://relay-allocations.services.api.unity.com/v1";

    private const string PasswordDomain = "CGS:lobby-password:v1:";
    private const int MaxPassword = 64;
    private static readonly TimeSpan JoinPause = TimeSpan.FromSeconds(1.1); // the service allows one a second

    private string _token = "", _player = "";
    private DateTime _tokenEnds;

    private sealed class ServiceException(HttpStatusCode status, string reason) : Exception(reason)
    {
        public HttpStatusCode Status => status;
        public bool IsWrongPassword => Message.Contains("password", StringComparison.OrdinalIgnoreCase);
    }

    private async Task<JsonNode?> Send(HttpMethod method, string url, JsonNode? content)
    {
        if (url != SignIn && DateTime.UtcNow > _tokenEnds)
            await SignInAnonymously();
        using var request = new HttpRequestMessage(method, url);
        if (url == SignIn)
        {
            request.Headers.Add("ProjectId", ProjectId);
            request.Headers.Add("UnityEnvironment", "production");
        }
        else
        {
            request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _token);
        }

        if (content != null)
            request.Content = JsonContent.Create(content);
        try
        {
            using var response = await http.SendAsync(request);
            var text = await response.Content.ReadAsStringAsync();
            if (response.IsSuccessStatusCode)
                return text == "" ? null : JsonNode.Parse(text);
            string? detail = null;
            try
            {
                detail = (string?)JsonNode.Parse(text)?["detail"];
            }
            catch (System.Text.Json.JsonException)
            {
                // The status has to do
            }

            throw new ServiceException(response.StatusCode, detail ?? response.ReasonPhrase ?? "no reason given");
        }
        catch (Exception e) when (e is HttpRequestException or TaskCanceledException)
        {
            throw new BridgeException("Unity's servers cannot be reached: " + e.Message);
        }
    }

    // A session of its own for each run, so that several bridges are several players.
    private async Task SignInAnonymously()
    {
        try
        {
            var answer = (await Send(HttpMethod.Post, SignIn, new JsonObject()))!;
            _token = (string)answer["idToken"]!;
            _player = (string)answer["userId"]!;
            _tokenEnds = DateTime.UtcNow.AddSeconds(int.Parse(answer["expiresIn"]!.ToString()) - 120);
        }
        catch (ServiceException e)
        {
            throw new BridgeException("Unity did not let the bridge sign in: " + e.Message);
        }
    }

    // --- Rooms ---

    /// <summary>What CGS makes of a password before the service gets it.</summary>
    public static string? ServicePassword(string password) => password == "" ? null
        : Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(PasswordDomain + password)));

    private static Room ReadRoom(JsonNode lobby)
    {
        var most = (int?)lobby["maxPlayers"] ?? 0;
        return new Room((string)lobby["id"]!, (string?)lobby["name"] ?? "", most - ((int?)lobby["availableSlots"] ?? 0),
            most, (bool?)lobby["hasPassword"] ?? false, (string?)lobby["data"]?["RelayJoinCode"]?["value"]);
    }

    public async Task<IReadOnlyList<Room>> ListRooms()
    {
        try
        {
            var answer = await Send(HttpMethod.Post, Lobby + "/query", new JsonObject { ["count"] = 50 });
            return answer?["results"]?.AsArray().Select(lobby => ReadRoom(lobby!)).ToList() ?? [];
        }
        catch (ServiceException e)
        {
            throw new BridgeException("The rooms cannot be listed: " + e.Message);
        }
    }

    public async Task<Room> JoinRoom(string code, string password)
    {
        if (password.Length > MaxPassword)
            throw new BridgeException($"A password has at most {MaxPassword} characters");
        try
        {
            return await JoinRoomWith(code, ServicePassword(password));
        }
        catch (ServiceException e) when (e.IsWrongPassword && password.Length >= 8)
        {
            // Versions of CGS from before passwords were hashed
            await Task.Delay(JoinPause);
            try
            {
                return await JoinRoomWith(code, password);
            }
            catch (ServiceException)
            {
                throw new BridgeException("The password is wrong");
            }
        }
        catch (ServiceException e)
        {
            throw new BridgeException(e switch
            {
                { IsWrongPassword: true } => password == "" ? "This room has a password" : "The password is wrong",
                { Status: HttpStatusCode.BadRequest } => $"{code} is not a room code",
                { Status: HttpStatusCode.NotFound } => "There is no room with this code. Is it still open?",
                { Status: HttpStatusCode.Conflict } => "This room is full",
                _ => "The room cannot be joined: " + e.Message
            });
        }
    }

    private async Task<Room> JoinRoomWith(string code, string? password)
    {
        if (DateTime.UtcNow > _tokenEnds)
            await SignInAnonymously();
        var content = new JsonObject
        {
            ["lobbyCode"] = code, ["player"] = new JsonObject { ["id"] = _player, ["data"] = new JsonObject() }
        };
        if (password != null)
            content["password"] = password;
        return ReadRoom((await Send(HttpMethod.Post, Lobby + "/joinbycode", content))!);
    }

    public async Task LeaveRoom(Room room)
    {
        try
        {
            await Send(HttpMethod.Delete, $"{Lobby}/{room.Id}/players/{_player}", null);
        }
        catch (ServiceException)
        {
            // It does not exist any more
        }
    }

    // --- Relay ---

    /// <summary>Gets a place in the game. Each player needs one.</summary>
    public async Task<RelayTicket> JoinRelay(string code)
    {
        try
        {
            var answer = await Send(HttpMethod.Post, Relay + "/join", new JsonObject { ["joinCode"] = code });
            return ReadTicket(answer!["data"]!["allocation"]!);
        }
        catch (ServiceException e)
        {
            throw new BridgeException("The game cannot be reached: " + e.Message);
        }
    }

    public static RelayTicket ReadTicket(JsonNode allocation)
    {
        var server = allocation["serverEndpoints"]!.AsArray().FirstOrDefault(end => (string?)end!["connectionType"] == "wss")
                     ?? throw new BridgeException("The relay offers no secure WebSocket");
        byte[] Data(string name) => Convert.FromBase64String((string)allocation[name]!);
        return new RelayTicket(new Uri($"wss://{(string)server["host"]!}:{(int)server["port"]!}/"), Data("allocationIdBytes"),
            Data("connectionData"), Data("hostConnectionData"), Data("key"));
    }
}
