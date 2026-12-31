// SPDX-License-Identifier: MIT

using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Threading.Channels;

namespace Cgs3ds.Bridge;

/// <summary>Straight to a host in the same network.</summary>
public sealed class UdpLink : ILink
{
    private readonly Socket _socket;
    private readonly byte[] _buffer = new byte[2048];

    public UdpLink(IPEndPoint host)
    {
        _socket = new Socket(host.AddressFamily, SocketType.Dgram, ProtocolType.Udp) { Blocking = false };
        _socket.Connect(host);
    }

    public int Overhead => 0;
    public bool IsReady => true;
    public string? Error => null;

    public void Update(double now)
    {
    }

    public void Send(ReadOnlySpan<byte> packet)
    {
        try
        {
            _socket.Send(packet);
        }
        catch (SocketException)
        {
            // As good as lost on the way. Nobody listening there shows by the lack of answers.
        }
    }

    public bool TryReceive(out byte[] packet)
    {
        packet = [];
        try
        {
            if (_socket.Available == 0)
                return false;
            packet = _buffer.AsSpan(0, _socket.Receive(_buffer)).ToArray();
            return true;
        }
        catch (SocketException)
        {
            return false;
        }
    }

    public void Dispose() => _socket.Dispose();
}

/// <summary>What the relay service says about a place in a game.</summary>
public sealed record RelayTicket(Uri Address, byte[] AllocationId, byte[] ConnectionData, byte[] HostConnectionData,
    byte[] Key);

/// <summary>To a host anywhere, through Unity Relay. Uses its WebSockets, as CGS does in browsers.</summary>
public sealed class RelayLink : ILink
{
    private enum Kind : byte
    {
        Bind = 0, BindReceived = 1, Ping = 2, ConnectRequest = 3, Accepted = 6, Rejected = 8, Disconnect = 9, Relay = 10,
        Error = 12
    }

    private const int DataSize = 255, IdSize = 16;
    private const double RetryInterval = 1, PingInterval = 0.5;

    private readonly RelayTicket _ticket;
    private readonly ClientWebSocket _socket = new();
    private readonly CancellationTokenSource _stop = new();
    private readonly Channel<byte[]> _outgoing = Channel.CreateUnbounded<byte[]>();
    private readonly ConcurrentQueue<byte[]> _incoming = new();
    private readonly Queue<byte[]> _packets = new();
    private readonly Task _task;
    private volatile string? _socketError;
    private volatile bool _isOpen;
    private byte[]? _host;
    private bool _isBound;
    private ushort _nonce;
    private double _asked = -10, _spoken;

    public RelayLink(RelayTicket ticket)
    {
        _ticket = ticket;
        _task = Run();
    }

    public int Overhead => 4 + 2 * IdSize + 2;
    public bool IsReady => _host != null;
    public string? Error { get; private set; }

    private async Task Run()
    {
        try
        {
            await _socket.ConnectAsync(_ticket.Address, _stop.Token);
            _isOpen = true;
            await Task.WhenAny(SendAll(), ReceiveAll()).Unwrap();
        }
        catch (Exception e) when (e is WebSocketException or OperationCanceledException or IOException)
        {
            _socketError = "The connection to the relay failed: " + e.Message;
        }

        _socketError ??= "The relay has closed the connection";
    }

    private async Task SendAll()
    {
        await foreach (var message in _outgoing.Reader.ReadAllAsync(_stop.Token))
            await _socket.SendAsync(message, WebSocketMessageType.Binary, true, _stop.Token);
    }

    private async Task ReceiveAll()
    {
        var buffer = new byte[4096];
        while (true)
        {
            var length = 0;
            ValueWebSocketReceiveResult result;
            do
            {
                if (length == buffer.Length)
                    return; // no relay message is that long
                result = await _socket.ReceiveAsync(buffer.AsMemory(length), _stop.Token);
                length += result.Count;
            } while (!result.EndOfMessage);

            if (result.MessageType == WebSocketMessageType.Close)
                return;
            _incoming.Enqueue(buffer.AsSpan(0, length).ToArray());
        }
    }

    private static ByteWriter Begin(Kind kind) => new ByteWriter().U8(0xDA).U8(0x72).U8(0).U8((int)kind);

    private void Post(ByteWriter w) => _outgoing.Writer.TryWrite(w.ToArray());

    /// <summary>Proves to the relay that this is who has got the place.</summary>
    public static byte[] BindMessage(RelayTicket ticket, ushort nonce)
    {
        var data = new ByteWriter().U8(DataSize).Bytes(ticket.ConnectionData)
            .Zeros(DataSize - ticket.ConnectionData.Length).ToArray();
        var signed = new ByteWriter().U8(0xDA).U8(0x72).U8(0).U8(0).U8(0).U16(nonce).Bytes(data);
        return Begin(Kind.Bind).U8(0).U16(nonce).Bytes(data).Bytes(HMACSHA256.HashData(ticket.Key, signed.Span))
            .ToArray();
    }

    public void Update(double now)
    {
        while (_incoming.TryDequeue(out var message))
            Take(message);
        Error ??= _socketError;
        if (Error != null || !_isOpen)
            return;
        if (_host == null)
        {
            if (now - _asked < RetryInterval)
                return;
            _asked = _spoken = now;
            if (!_isBound)
                _outgoing.Writer.TryWrite(BindMessage(_ticket, _nonce++));
            else
                Post(Begin(Kind.ConnectRequest).Bytes(_ticket.AllocationId).U8(DataSize)
                    .Bytes(_ticket.HostConnectionData).Zeros(DataSize - _ticket.HostConnectionData.Length));
        }
        else if (now - _spoken >= PingInterval)
        {
            _spoken = now;
            Post(Begin(Kind.Ping).Bytes(_ticket.AllocationId).U16(1));
        }
    }

    private void Take(byte[] message)
    {
        if (message.Length < 4 || message[0] != 0xDA || message[1] != 0x72)
            return;
        switch ((Kind)message[3])
        {
            case Kind.BindReceived:
                _isBound = true;
                _asked = -10;
                break;
            case Kind.Accepted when message.Length >= 4 + 2 * IdSize:
                _host = message[4..(4 + IdSize)];
                break;
            case Kind.Rejected:
                Error = "The relay did not let the bridge connect to the host";
                break;
            case Kind.Disconnect:
                Error = "The host has left the relay";
                break;
            case Kind.Relay when message.Length >= Overhead:
                var length = BinaryPrimitives.ReadUInt16BigEndian(message.AsSpan(Overhead - 2));
                if (length == message.Length - Overhead)
                    _packets.Enqueue(message[Overhead..]);
                break;
            case Kind.Error when message.Length > 4 + IdSize:
                Error = $"The relay reports error {message[4 + IdSize]}";
                break;
        }
    }

    public void Send(ReadOnlySpan<byte> packet)
    {
        if (_host != null)
            Post(Begin(Kind.Relay).Bytes(_ticket.AllocationId).Bytes(_host).U8(packet.Length >> 8).U8(packet.Length)
                .Bytes(packet));
    }

    public bool TryReceive(out byte[] packet) => _packets.TryDequeue(out packet!);

    public void Dispose()
    {
        if (_host != null)
            Post(Begin(Kind.Disconnect).Bytes(_ticket.AllocationId).Bytes(_host));
        _outgoing.Writer.TryComplete();
        _ = Finish();
    }

    // Lets the last messages out, so that the host knows at once that the player has left.
    private async Task Finish()
    {
        await Task.WhenAny(_outgoing.Reader.Completion, Task.Delay(1000));
        await Task.Delay(100);
        await _stop.CancelAsync();
        await Task.WhenAny(_task, Task.Delay(1000));
        _socket.Dispose();
    }
}
