// SPDX-License-Identifier: MIT

using System.Diagnostics;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using Cgs3ds.Bridge;

const string usage = """
    Lets players on a Nintendo 3DS join a game of Card Game Simulator that somebody hosts on another device.

    cgs3ds-bridge <room code> [--password <password>]   joins an Internet game through CGS's relay
    cgs3ds-bridge --lan [<address>]                     joins a game in the local network, or finds one.
                                                    When it ends, waits for the next one
    cgs3ds-bridge --list                                lists the open Internet games

    --port <port>    where the 3DS players connect to, if not 17777

    Leave it running while you play. On the 3DS, choose Multiplayer: the game shows up there as if a 3DS in the same
    network hosted it. If it does not, enter the address that the bridge shows.
    """;

string? code = null, password = null, address = null;
bool isLan = false, isList = false;
var port = Session.DefaultPort;
for (var i = 0; i < args.Length; i++)
{
    var hasValue = i + 1 < args.Length && !args[i + 1].StartsWith("--");
    switch (args[i])
    {
        case "--lan":
            isLan = true;
            address = hasValue ? args[++i] : null;
            break;
        case "--list":
            isList = true;
            break;
        case "--password" when hasValue:
            password = args[++i];
            break;
        case "--port" when hasValue && int.TryParse(args[i + 1], out port) && port is > 0 and < 65536:
            i++;
            break;
        case var text when code == null && !text.StartsWith('-'):
            code = text.Trim().ToUpperInvariant();
            break;
        default:
            Console.Error.WriteLine(usage);
            return 2;
    }
}

if ((code != null ? 1 : 0) + (isLan ? 1 : 0) + (isList ? 1 : 0) != 1)
{
    Console.Error.WriteLine(usage);
    return 2;
}

using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(15) };
var services = new UnityServices(http);
Room? room = null;
try
{
    if (isList)
    {
        var rooms = await services.ListRooms();
        foreach (var open in rooms)
            Console.WriteLine($"{open.Name}: {open.Players} of {open.MaxPlayers} players{(open.HasPassword ? ", with a password" : "")}");
        Console.WriteLine(rooms.Count == 0 ? "No games are open" : "To join one, its host has to tell you the room code.");
        return 0;
    }

    using var stop = new CancellationTokenSource();
    using var interrupt = PosixSignalRegistration.Create(PosixSignal.SIGINT, Stop);
    using var terminate = PosixSignalRegistration.Create(PosixSignal.SIGTERM, Stop);
    if (isLan)
    {
        await PlayInLan(stop.Token);
    }
    else
    {
        room = await services.JoinRoom(code!, password ?? "");
        if (room.RelayCode == null)
            throw new BridgeException("The room has no game to join");
        await Play(new RelayHost(services, room.Name, room.RelayCode), null, stop.Token);
    }

    await Task.Delay(500, CancellationToken.None); // so that the relay hears that the players have left
    return 0;

    void Stop(PosixSignalContext context)
    {
        context.Cancel = true;
        stop.Cancel();
    }
}
catch (BridgeException e)
{
    Console.Error.WriteLine(e.Message);
    return 1;
}
catch (SocketException e)
{
    Console.Error.WriteLine($"Port {port} cannot be used: {e.Message}");
    return 1;
}
finally
{
    if (room != null)
        await LeaveRoom(room);
}

async Task LeaveRoom(Room joined)
{
    try
    {
        await services.LeaveRoom(joined);
    }
    catch (BridgeException)
    {
        // Unity notices by itself, later
    }
}

// Goes from one game to the next, as people end theirs and host others.
async Task PlayInLan(CancellationToken stop)
{
    IPEndPoint? known = null;
    if (address != null && !IPEndPoint.TryParse(address, out known))
        throw new BridgeException($"{address} is not an address such as 192.168.0.5");
    if (known is { Port: 0 })
        known.Port = Lan.GamePort;
    var failed = new HashSet<IPEndPoint>();
    string? told = null;
    while (!stop.IsCancellationRequested)
    {
        LanHost? host = null;
        if (known != null)
        {
            host = new LanHost("CGS", known);
        }
        else
        {
            var games = await Lan.FindGames(TimeSpan.FromSeconds(2));
            var next = games.Where(game => !failed.Contains(game.Host)).ToList();
            if (next.Count > 0)
                host = new LanHost(next[0].Game, next[0].Host);
            failed.Clear(); // those get another chance after the others
        }

        if (host == null)
        {
            Tell("Waiting for a game in this network...");
        }
        else if (await Play(host, known == null ? new LanWatch(host) : null, stop) is { } problem)
        {
            Tell(problem);
            failed.Add(host.Address);
        }
        else
        {
            told = null;
            continue;
        }

        await Task.WhenAny(Task.Delay(1000, stop));
    }

    // The same is not worth telling again and again
    void Tell(string text)
    {
        if (told != text)
            Log(text);
        told = text;
    }
}

// Until it ends. Returns why it could not be joined, or null. Games that are not in the local network end the program.
async Task<string?> Play(IGameHost host, LanWatch? watch, CancellationToken stop)
{
    using var session = new Session(host, http, port, Log);
    var clock = Stopwatch.StartNew();
    var isReady = false;
    while (!stop.IsCancellationRequested)
    {
        session.Update(clock.Elapsed.TotalSeconds);
        if (session.Error != null)
            return isLan ? session.Error : throw new BridgeException(session.Error);
        if (!isReady && session.GameId != "")
        {
            isReady = true;
            Log($"Ready for {session.GameName}{(host is LanHost lan ? $" at {lan.Address}" : "")}. On the 3DS, choose Multiplayer.");
            Console.WriteLine($"If the game does not show up there, enter {string.Join(" or ", OwnAddresses()
                .Select(own => session.Port == Session.DefaultPort ? $"{own}" : $"{own}:{session.Port}"))}");
            Console.WriteLine("Press Ctrl+C to end it.");
        }

        if (isLan && (session.HasEnded || (isReady && watch?.IsGone(session.IsIdle, clock.Elapsed.TotalSeconds) == true)))
        {
            Log("The game has ended. Looking for another one...");
            return null;
        }

        await Task.Delay(8, CancellationToken.None);
    }

    return null;
}

static void Log(string text) => Console.WriteLine($"{DateTime.Now:HH:mm:ss} {text}");

static IEnumerable<IPAddress> OwnAddresses() => NetworkInterface.GetAllNetworkInterfaces()
    .Where(network => network.OperationalStatus == OperationalStatus.Up &&
                      network.NetworkInterfaceType != NetworkInterfaceType.Loopback &&
                      network.GetIPProperties().GatewayAddresses.Count > 0)
    .SelectMany(network => network.GetIPProperties().UnicastAddresses)
    .Select(own => own.Address).Where(own => own.AddressFamily == AddressFamily.InterNetwork);

internal sealed class LanHost(string name, IPEndPoint address) : IGameHost
{
    public string Name => name;
    public IPEndPoint Address => address;
    public Task<ILink> Connect() => Task.FromResult<ILink>(new UdpLink(address));
}

/// <summary>Asks now and then whether the host is still there, as nobody notices while no 3DS plays.</summary>
internal sealed class LanWatch(LanHost host)
{
    private const double Interval = 3;
    private const int Patience = 3; // questions and answers can get lost

    private Task<IReadOnlyList<(IPEndPoint Host, string Game)>>? _asking;
    private double _next = Interval;
    private int _misses;

    public bool IsGone(bool isIdle, double now)
    {
        if (!isIdle)
        {
            _misses = 0;
            _next = now + Interval;
        }

        if (_asking == null)
        {
            if (now >= _next)
                _asking = Lan.FindGames(TimeSpan.FromSeconds(1.5));
            return false;
        }

        if (!_asking.IsCompleted)
            return false;
        var answer = _asking.IsCompletedSuccessfully ? _asking.Result.FirstOrDefault(game => game.Host.Equals(host.Address)) : default;
        _asking = null;
        _next = now + Interval;
        if (!isIdle)
            return false;
        _misses = answer.Host == null ? _misses + 1 : 0;
        return _misses >= Patience || (answer.Host != null && answer.Game != host.Name);
    }
}

internal sealed class RelayHost(UnityServices services, string name, string code) : IGameHost
{
    public string Name => name;
    public async Task<ILink> Connect() => new RelayLink(await services.JoinRelay(code));
}
