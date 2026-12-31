// SPDX-License-Identifier: MIT

using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;

namespace Cgs3ds.Bridge;

/// <summary>Finds games of CGS in the local network.</summary>
public static class Lan
{
    public const int GamePort = 7777;
    private const int DiscoveryPort = 47777;
    private const ulong Application = 3669091806144196816; // the same in all copies of CGS

    public static async Task<IReadOnlyList<(IPEndPoint Host, string Game)>> FindGames(TimeSpan time)
    {
        using var client = new UdpClient(0) { EnableBroadcast = true };
        var question = new ByteWriter().U64(Application).U8(0).ToArray();
        foreach (var address in Broadcasts())
            try
            {
                await client.SendAsync(question, new IPEndPoint(address, DiscoveryPort));
            }
            catch (SocketException)
            {
                // Not every network lets everybody be asked
            }

        var found = new Dictionary<IPEndPoint, string>();
        using var stop = new CancellationTokenSource(time);
        try
        {
            while (true)
            {
                var answer = await client.ReceiveAsync(stop.Token);
                if (ReadAnswer(answer.Buffer) is { } game)
                    found[new IPEndPoint(answer.RemoteEndPoint.Address, game.Port)] = game.Name;
            }
        }
        catch (OperationCanceledException)
        {
            return found.Select(game => (game.Key, game.Value)).ToList();
        }
    }

    public static (int Port, string Name)? ReadAnswer(byte[] answer)
    {
        try
        {
            var r = new ByteReader(answer);
            if (r.U64() != Application || r.U8() != 1)
                return null;
            var port = r.U16();
            var length = r.I32();
            return length < 0 || length > r.Remaining / 2 ? null
                : (port, Encoding.Unicode.GetString(r.Bytes(length * 2)));
        }
        catch (ProtocolException)
        {
            return null;
        }
    }

    private static IEnumerable<IPAddress> Broadcasts()
    {
        yield return IPAddress.Broadcast;
        yield return IPAddress.Loopback;
        foreach (var address in NetworkInterface.GetAllNetworkInterfaces()
                     .Where(network => network.OperationalStatus == OperationalStatus.Up)
                     .SelectMany(network => network.GetIPProperties().UnicastAddresses)
                     .Where(address => address.Address.AddressFamily == AddressFamily.InterNetwork))
        {
            byte[] bytes = address.Address.GetAddressBytes(), mask = address.IPv4Mask.GetAddressBytes();
            yield return new IPAddress(bytes.Zip(mask, (a, b) => (byte)(a | ~b)).ToArray());
        }
    }
}
