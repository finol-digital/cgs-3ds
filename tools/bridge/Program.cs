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
    cgs3ds-bridge --lan [<address>]                     joins a game in the local network, or finds one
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

    IGameHost host;
    if (isLan)
    {
        host = await FindLanGame();
    }
    else
    {
        room = await services.JoinRoom(code!, password ?? "");
        if (room.RelayCode == null)
            throw new BridgeException("The room has no game to join");
        host = new RelayHost(services, room.Name, room.RelayCode);
    }

    using var stop = new CancellationTokenSource();
    using var interrupt = PosixSignalRegistration.Create(PosixSignal.SIGINT, Stop);
    using var terminate = PosixSignalRegistration.Create(PosixSignal.SIGTERM, Stop);
    using (var session = new Session(host, http, port, Log))
    {
        Console.WriteLine($"Joining {host.Name}...");
        var clock = Stopwatch.StartNew();
        var isReady = false;
        while (!stop.IsCancellationRequested)
        {
            session.Update(clock.Elapsed.TotalSeconds);
            if (session.Error != null)
                throw new BridgeException(session.Error);
            if (!isReady && session.GameId != "")
            {
                isReady = true;
                Console.WriteLine($"Ready for {session.GameName}. On the 3DS, choose Multiplayer.");
                Console.WriteLine($"If the game does not show up there, enter {string.Join(" or ", OwnAddresses()
                    .Select(own => session.Port == Session.DefaultPort ? $"{own}" : $"{own}:{session.Port}"))}");
                Console.WriteLine("Press Ctrl+C to end it.");
            }

            await Task.Delay(8, CancellationToken.None);
        }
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

async Task<IGameHost> FindLanGame()
{
    if (address != null)
    {
        if (!IPEndPoint.TryParse(address, out var end))
            throw new BridgeException($"{address} is not an address such as 192.168.0.5");
        return new LanHost("CGS", end.Port == 0 ? new IPEndPoint(end.Address, Lan.GamePort) : end);
    }

    Console.WriteLine("Looking for games in this network...");
    var games = await Lan.FindGames(TimeSpan.FromSeconds(3));
    if (games.Count == 0)
        throw new BridgeException("There is no game in this network. If you know where one is, add its address.");
    foreach (var game in games)
        Console.WriteLine($"{game.Game} at {game.Host}");
    return new LanHost(games[0].Game, games[0].Host);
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
    public Task<ILink> Connect() => Task.FromResult<ILink>(new UdpLink(address));
}

internal sealed class RelayHost(UnityServices services, string name, string code) : IGameHost
{
    public string Name => name;
    public async Task<ILink> Connect() => new RelayLink(await services.JoinRelay(code));
}
