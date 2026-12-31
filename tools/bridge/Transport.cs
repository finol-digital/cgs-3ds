// SPDX-License-Identifier: MIT
//
// The connection to a game of CGS, as Unity Transport makes it: packets with a token that identifies the
// connection, and on top of them a stream of messages that arrives completely and in order. Written from how
// it behaves on the wire, only as far as the bridge needs it.

using System.Security.Cryptography;

namespace Cgs3ds.Bridge;

/// <summary>Carries packets to the host of a game and back.</summary>
public interface ILink : IDisposable
{
    /// <summary>Bytes that this link adds to each packet, which count towards its size.</summary>
    int Overhead { get; }

    bool IsReady { get; }

    /// <summary>Why it does not work any more, or null.</summary>
    string? Error { get; }

    void Update(double now);
    void Send(ReadOnlySpan<byte> packet);
    bool TryReceive(out byte[] packet);
}

/// <summary>Times are in seconds.</summary>
public sealed class Transport(ILink link) : IDisposable
{
    private const int MaxStreamPart = 960; // fits the smallest packets that Unity Transport ever uses
    private const int Window = 64;
    private const int ReliablePipeline = 3;
    private const double RequestInterval = 1, ConnectTime = 20, HeartbeatInterval = 0.5, Silence = 30;
    private const int MaxMessage = 16 << 20;

    private enum Kind : byte { Data = 1, Disconnect, Heartbeat, MtuCheck, MtuAnswer }

    private sealed class Sent
    {
        public required ushort Number;
        public required byte[] Part;
        public double Time;
        public bool IsRepeated;
    }

    private readonly byte[] _token = RandomNumberGenerator.GetBytes(8);
    private readonly Queue<byte[]> _waiting = new();
    private readonly List<Sent> _sent = [];
    private readonly Dictionary<ushort, byte[]> _early = [];
    private readonly Queue<byte[]> _messages = new();
    private byte[] _stream = new byte[4096];
    private int _streamLength;
    private ushort _nextOut, _nextIn, _highestIn = ushort.MaxValue;
    private ulong _seen = ulong.MaxValue; // bit n is set if the packet n before the highest has arrived
    private bool _mustAnswer;
    private double _started = -1, _requested = -10, _spoken, _heard, _roundTrip = 0.2;

    public bool IsConnected { get; private set; }
    public string? Error { get; private set; }

    /// <summary>Sends one batch of messages, after all that were sent before.</summary>
    public void Send(ReadOnlySpan<byte> message)
    {
        var bytes = new ByteWriter().I32(message.Length).Bytes(message).ToArray();
        for (var at = 0; at < bytes.Length; at += MaxStreamPart)
            _waiting.Enqueue(bytes.AsSpan(at, Math.Min(MaxStreamPart, bytes.Length - at)).ToArray());
    }

    public bool TryReceive(out byte[] message) => _messages.TryDequeue(out message!);

    public void Update(double now)
    {
        if (Error != null)
            return;
        if (_started < 0)
            _started = _heard = now;
        link.Update(now);
        while (Error == null && link.TryReceive(out var packet))
            Take(packet, now);
        Error ??= link.Error;
        if (Error != null)
            return;
        if (!IsConnected)
        {
            if (now - _started > ConnectTime)
                Error = "The game did not answer";
            else if (link.IsReady && now - _requested >= RequestInterval)
            {
                _requested = now;
                link.Send(new ByteWriter().Bytes("UTP"u8).U8(1).U8(1).Bytes(_token).Span);
            }

            return;
        }

        if (now - _heard > Silence)
        {
            Error = "The connection to the game was lost";
            return;
        }

        SendParts(now);
        if (_mustAnswer)
            SendAnswer(now);
        else if (now - _spoken >= HeartbeatInterval)
            SendPacket(Begin(Kind.Heartbeat), now);
    }

    public void Dispose()
    {
        if (IsConnected && Error == null)
        {
            SendParts(_heard);
            // This one is not repeated if it gets lost, so say it more than once
            for (var i = 0; i < 3; i++)
                link.Send(Begin(Kind.Disconnect).Span);
        }

        link.Dispose();
    }

    private ByteWriter Begin(Kind kind) => new ByteWriter().U8((int)kind).Bytes(_token);

    private void SendPacket(ByteWriter w, double now)
    {
        link.Send(w.Span);
        _spoken = now;
    }

    private ByteWriter BeginReliable(bool isAnswer, ushort number) => Begin(Kind.Data).U8(ReliablePipeline)
        .U8(isAnswer ? 1 : 0).U8(0).U16(0).U16(number).U16(_highestIn).U64(_seen);

    private void SendParts(double now)
    {
        var patience = Math.Clamp(_roundTrip * 1.5 + 0.05, 0.1, 0.75);
        foreach (var sent in _sent.Where(sent => now - sent.Time > patience))
        {
            sent.Time = now;
            sent.IsRepeated = true;
            SendPacket(BeginReliable(false, sent.Number).Bytes(sent.Part), now);
            _mustAnswer = false;
        }

        while (_waiting.Count > 0 && (_sent.Count == 0 || (ushort)(_nextOut - _sent[0].Number) < Window))
        {
            var sent = new Sent { Number = _nextOut++, Part = _waiting.Dequeue(), Time = now };
            _sent.Add(sent);
            SendPacket(BeginReliable(false, sent.Number).Bytes(sent.Part), now);
            _mustAnswer = false;
        }
    }

    private void SendAnswer(double now)
    {
        SendPacket(BeginReliable(true, 0).U8(0), now);
        _mustAnswer = false;
    }

    private void Take(byte[] packet, double now)
    {
        if (packet.Length == 13 && packet.AsSpan(0, 5).SequenceEqual("UTP\u0001\u0002"u8))
        {
            if (packet.AsSpan(5, 8).SequenceEqual(_token))
            {
                IsConnected = true;
                _heard = now;
            }

            return;
        }

        if (packet.Length < 9 || !packet.AsSpan(1, 8).SequenceEqual(_token))
            return;
        _heard = now;
        switch ((Kind)packet[0])
        {
            case Kind.Data when packet.Length > 10 && packet[9] == ReliablePipeline:
                TakeReliable(new ByteReader(packet.AsMemory(10)), now);
                break;
            case Kind.Disconnect:
                Error = "The game has ended, or the host does not let anybody else join";
                break;
            case Kind.MtuCheck:
                SendPacket(Begin(Kind.MtuAnswer).U16(2).U16(packet.Length + link.Overhead), now);
                break;
        }
    }

    private void TakeReliable(ByteReader r, double now)
    {
        if (r.Remaining < 16)
            return;
        var isAnswer = r.U8() == 1;
        r.Skip(3);
        var number = r.U16();
        Confirm(r.U16(), r.U64(), now);
        if (isAnswer)
            return;
        _mustAnswer = true;
        var ahead = (short)(number - _highestIn);
        if (ahead > 0)
        {
            _seen = ahead < 64 ? (_seen << ahead) | 1 : 1;
            _highestIn = number;
        }
        else if (-ahead < 64)
        {
            _seen |= 1UL << -ahead;
        }

        if ((short)(number - _nextIn) < 0)
            return; // for the second time
        _early[number] = r.Bytes(r.Remaining);
        while (_early.Remove(_nextIn, out var part))
        {
            _nextIn++;
            Append(part);
        }
    }

    private void Confirm(ushort highest, ulong seen, double now)
    {
        _sent.RemoveAll(sent =>
        {
            int behind = (short)(highest - sent.Number);
            if (behind < 0 || (behind < 64 && (seen >> behind & 1) == 0))
                return false;
            if (!sent.IsRepeated)
                _roundTrip += (now - sent.Time - _roundTrip) / 8;
            return true;
        });
    }

    private void Append(byte[] part)
    {
        if (_streamLength + part.Length > _stream.Length)
            Array.Resize(ref _stream, Math.Max(_stream.Length * 2, _streamLength + part.Length));
        part.CopyTo(_stream, _streamLength);
        _streamLength += part.Length;
        var at = 0;
        while (_streamLength - at >= 4)
        {
            var length = BitConverter.ToInt32(_stream, at);
            if (length is < 0 or > MaxMessage)
            {
                Error = "The game sent something that this version does not know";
                return;
            }

            if (_streamLength - at - 4 < length)
                break;
            _messages.Enqueue(_stream.AsSpan(at + 4, length).ToArray());
            at += 4 + length;
        }

        _stream.AsSpan(at, _streamLength - at).CopyTo(_stream);
        _streamLength -= at;
    }
}
