// SPDX-License-Identifier: MIT
//
// The messages of Netcode for GameObjects 3, as far as a player who joins a game of CGS gets and sends them.
// Written from how they look on the wire.

using System.IO.Hashing;
using System.Text;

namespace Cgs3ds.Bridge;

public enum MessageKind : uint
{
    ConnectionApproved, ConnectionRequest, ChangeOwnership, ClientConnected, ClientDisconnected, ClientRpc, CreateObject,
    DestroyObject, DisconnectReason, ForwardClientRpc, ForwardServerRpc, Named, NetworkTransform, NetworkVariableDelta,
    ParentSync, Proxy, Rpc, SceneEvent, ServerLog, ServerRpc, SessionOwner, TimeSync, Unnamed, AnticipationPing,
    AnticipationPong
}

/// <summary>An object of the game, as it is announced to a player.</summary>
public sealed record ObjectInfo(ulong Id, ulong Owner, uint Prefab, bool IsPlayer, List<ByteReader> Variables);

/// <summary>What a game of CGS tells a player who has joined.</summary>
public interface IGameEvents
{
    void OnApproved(ulong clientId);
    void OnCreated(ObjectInfo info);
    void OnDestroyed(ulong id);
    void OnOwner(ulong id, ulong owner);

    /// <summary>Changes to variables, by their number.</summary>
    void OnVariables(ulong id, IReadOnlyList<(int Index, ByteReader Change)> changes);

    void OnCall(ulong id, uint method, ByteReader parameters);
}

public sealed class Netcode(Transport transport, IGameEvents events) : IDisposable
{
    private const int BatchMagic = 0x1160, BatchHeader = 16, MaxPerBatch = 64;
    private const double ApprovalTime = 15;

    /// <summary>What to say to a host that speaks differently.</summary>
    public const string OtherVersion = "The host did not let the bridge join. Does it have CGS 1.175 or newer?";

    private static readonly (string Name, int Version)[] Messages =
    [
        ("ConnectionApprovedMessage", 2), ("ConnectionRequestMessage", 1), ("ChangeOwnershipMessage", 0),
        ("ClientConnectedMessage", 0), ("ClientDisconnectedMessage", 0), ("ClientRpcMessage", 0),
        ("CreateObjectMessage", 0), ("DestroyObjectMessage", 2), ("DisconnectReasonMessage", 0),
        ("ForwardClientRpcMessage", 0), ("ForwardServerRpcMessage", 0), ("NamedMessage", 0),
        ("NetworkTransformMessage", 0), ("NetworkVariableDeltaMessage", 1), ("ParentSyncMessage", 0),
        ("ProxyMessage", 0), ("RpcMessage", 0), ("SceneEventMessage", 0), ("ServerLogMessage", 0),
        ("ServerRpcMessage", 0), ("SessionOwnerMessage", 0), ("TimeSyncMessage", 0), ("UnnamedMessage", 0),
        ("AnticipationCounterSyncPingMessage", 0), ("AnticipationCounterSyncPongMessage", 0)
    ];

    private static readonly uint[] Hashes = Messages.Select(message => Hash("Unity.Netcode." + message.Name)).ToArray();

    private readonly List<(MessageKind Kind, byte[] Content)> _outgoing = [];
    private MessageKind?[] _kinds = Messages.Select((_, i) => (MessageKind?)i).ToArray(); // by what the host calls them
    private uint[] _numbers = Messages.Select((_, i) => (uint)i).ToArray();
    private double _connected = -1;
    private int _sceneHandleSize; // depends on the version of Unity
    private string? _error, _reason;

    public ulong ClientId { get; private set; }
    public bool IsApproved { get; private set; }
    public string? Error => _reason ?? _error ?? transport.Error;

    public static uint Hash(string text) => XxHash32.HashToUInt32(Encoding.UTF8.GetBytes(text));

    /// <summary>The host only lets those join whose settings give the same number.</summary>
    public static ulong SettingsHash(IEnumerable<uint> prefabs)
    {
        const string protocol = "15.1.0";
        var w = new ByteWriter().U16(0).I32(protocol.Length).Bytes(Encoding.Unicode.GetBytes(protocol));
        foreach (var prefab in prefabs.Order())
            w.U32(prefab);
        // 30 ticks, no approval, the same prefabs, no scene management, sizes of variables, 4-byte method hashes
        w.U32(30).Bool(false).Bool(true).Bool(false).Bool(true).U8(0);
        return XxHash64.HashToUInt64(w.Span);
    }

    // --- Sending ---

    /// <summary>Calls a method on the host, which only the owner of the object may.</summary>
    public void CallOwned(ulong id, uint method, ByteWriter? parameters = null) =>
        Send(MessageKind.ServerRpc, Call(new ByteWriter(), id, method, parameters));

    /// <summary>Calls a method on the host that anybody may call.</summary>
    public void Call(ulong id, uint method, ByteWriter? parameters = null) =>
        Send(MessageKind.Rpc, Call(new ByteWriter().Packed64(ClientId), id, method, parameters));

    private static ByteWriter Call(ByteWriter w, ulong id, uint method, ByteWriter? parameters)
    {
        w.Packed64(id).Packed16(0).Packed32(method);
        return parameters == null ? w : w.Bytes(parameters.Span);
    }

    private void Send(MessageKind kind, ByteWriter content) => _outgoing.Add((kind, content.ToArray()));

    public static byte[] Batch(IEnumerable<(uint Number, byte[] Content)> messages)
    {
        var w = new ByteWriter();
        var count = 0;
        foreach (var (number, content) in messages)
        {
            w.Packed32(number).Packed32((uint)content.Length).Bytes(content);
            count++;
        }

        w.Zeros((8 - w.Length % 8) % 8);
        return new ByteWriter().U16(BatchMagic).U16(count).I32(BatchHeader + w.Length)
            .U64(XxHash64.HashToUInt64(w.Span)).Bytes(w.Span).ToArray();
    }

    private void Flush()
    {
        for (var at = 0; at < _outgoing.Count; at += MaxPerBatch)
            transport.Send(Batch(_outgoing.Skip(at).Take(MaxPerBatch)
                .Select(message => (_numbers[(int)message.Kind], message.Content))));
        _outgoing.Clear();
    }

    // --- Receiving ---

    public void Update(double now)
    {
        if (Error != null)
            return;
        Flush();
        transport.Update(now);
        if (transport.IsConnected && _connected < 0)
        {
            _connected = now;
            SendRequest();
        }

        try
        {
            while (_reason == null && transport.TryReceive(out var batch))
                Take(batch);
        }
        catch (ProtocolException e)
        {
            _error = "The game sent something that this version of the bridge does not know: " + e.Message;
        }

        if (!IsApproved && _connected >= 0 && now - _connected > ApprovalTime)
            _error ??= OtherVersion;
    }

    private void SendRequest()
    {
        var w = new ByteWriter().PackedInt(Messages.Length);
        for (var i = 0; i < Messages.Length; i++)
            w.U32(Hashes[i]).PackedInt(Messages[i].Version);
        Send(MessageKind.ConnectionRequest, w.U64(SettingsHash(Prefabs.Registered)));
        Flush();
    }

    private void Take(byte[] batch)
    {
        var r = new ByteReader(batch);
        if (r.U16() != BatchMagic)
            throw new ProtocolException("A batch does not start as it should");
        var count = r.U16();
        if (r.I32() != batch.Length || r.U64() != XxHash64.HashToUInt64(batch.AsSpan(BatchHeader)))
            throw new ProtocolException("A batch is damaged");
        for (var i = 0; i < count && _reason == null; i++)
        {
            var number = r.Packed32();
            var content = r.Part((int)r.Packed32());
            if (number < _kinds.Length && _kinds[number] is { } kind)
                Take(kind, content);
        }
    }

    private void Take(MessageKind kind, ByteReader r)
    {
        switch (kind)
        {
            case MessageKind.ConnectionApproved when !IsApproved:
                TakeApproval(r);
                break;
            case MessageKind.DisconnectReason:
                r.PackedInt();
                _reason = IsApproved ? "The host says: " + r.PlainText() : OtherVersion;
                break;
            case MessageKind.CreateObject:
                var parts = r.U8();
                for (var list = 2; list <= 4; list *= 2)
                    for (var i = (parts & list) != 0 ? r.PackedInt() : 0; i > 0; i--)
                        r.Packed64();
                if ((parts & 1) != 0)
                    events.OnCreated(ReadObject(r));
                break;
            case MessageKind.DestroyObject:
                events.OnDestroyed(r.Packed64());
                break;
            case MessageKind.ChangeOwnership:
                events.OnOwner(r.Packed64(), r.Packed64());
                break;
            case MessageKind.NetworkVariableDelta:
                TakeChanges(r);
                break;
            case MessageKind.ClientRpc:
                TakeCall(r);
                break;
            case MessageKind.Rpc:
                r.Packed64();
                TakeCall(r);
                break;
        }
    }

    private void TakeCall(ByteReader r)
    {
        var id = r.Packed64();
        r.Packed16();
        events.OnCall(id, r.Packed32(), r);
    }

    private void TakeChanges(ByteReader r)
    {
        var id = r.Packed64();
        if (r.Packed16() != 0)
            return; // no object of CGS has more than one behaviour with variables
        r.Skip(4); // how it was sent
        var changes = new List<(int, ByteReader)>();
        for (var i = 0; r.Remaining > 0; i++)
        {
            var size = r.PackedInt();
            if (size > 0)
                changes.Add((i, r.Part(size)));
        }

        events.OnVariables(id, changes);
    }

    private void TakeApproval(ByteReader r)
    {
        var count = r.PackedInt();
        if (count is < 1 or > 1000)
            throw new ProtocolException("The list of messages is wrong");
        _kinds = new MessageKind?[count];
        _numbers = new uint[Messages.Length];
        for (var i = 0; i < count; i++)
        {
            var kind = Array.IndexOf(Hashes, r.U32());
            r.PackedInt();
            if (kind < 0)
                continue;
            _kinds[i] = (MessageKind)kind;
            _numbers[kind] = (uint)i;
        }

        ClientId = r.Packed64();
        r.PackedInt(); // tick
        for (var i = r.I32(); i > 0; i--)
            r.U64(); // players
        var objects = ReadObjects(r);
        IsApproved = true;
        events.OnApproved(ClientId);
        foreach (var info in objects)
            events.OnCreated(info);
    }

    private List<ObjectInfo> ReadObjects(ByteReader r)
    {
        var start = r.Position;
        foreach (var size in (int[])[8, 4])
            try
            {
                r.Position = start;
                _sceneHandleSize = size;
                var objects = new List<ObjectInfo>();
                for (var i = r.U32(); i > 0; i--)
                    objects.Add(ReadObject(r));
                if (r.Remaining == 0)
                    return objects;
            }
            catch (ProtocolException)
            {
                // Then it has to be the other size
            }

        throw new ProtocolException("The objects of the game cannot be read");
    }

    private ObjectInfo ReadObject(ByteReader r)
    {
        const int player = 1, parent = 2, transformed = 8, latestParent = 0x10, ownership = 0x100, observers = 0x200,
            extraData = 0x800;
        var flags = r.U16();
        var prefab = r.U32();
        var id = r.Packed64();
        var owner = r.Packed64();
        if ((flags & parent) != 0)
        {
            r.Packed64();
            if ((flags & latestParent) != 0)
                r.Packed64();
        }

        if ((flags & ownership) != 0)
            r.U16();
        if ((flags & observers) != 0)
            for (var i = r.PackedInt(); i > 0; i--)
                r.Packed64();
        if ((flags & transformed) != 0)
            r.Skip(40);
        r.Skip(_sceneHandleSize);
        var state = r.Part(r.I32());
        if ((flags & extraData) != 0)
            state.Skip(state.I32());
        var variables = new List<ByteReader>();
        while (state.Remaining > 4)
            variables.Add(state.Part(state.I32()));
        return new ObjectInfo(id, owner, prefab, (flags & player) != 0, variables);
    }

    public void Dispose()
    {
        if (Error == null)
            Flush();
        transport.Dispose();
    }
}
