// SPDX-License-Identifier: MIT
//
// One player in a game of CGS: what it can ask the host for.

using System.Numerics;

namespace Cgs3ds.Bridge;

public sealed class CgsClient : ICgsPlayer, IGameEvents, IDisposable
{
    /// <summary>What the methods of CGS are called in the network. A changed signature gets another number.</summary>
    private static class Method
    {
        public static readonly uint
            SelectCardGame = Player("SelectCardGameServerRpc"),
            CardGameIs = Player("SelectCardGameOwnerClientRpc", "System.String,System.String,Unity.Netcode.ClientRpcParams"),
            UpdateName = Player("UpdateNameServerRpc", "System.String"),
            UpdatePoints = Player("UpdatePointsServerRpc", "System.Int32"),
            Echo = Player("ApplyPlayerTranslationServerRpc"),
            EchoAnswer = Player("ApplyPlayerTranslationOwnerClientRpc", "Unity.Netcode.ClientRpcParams"),
            CreateBoard = Player("CreateBoardServerRpc", "System.String,UnityEngine.Vector2,UnityEngine.Vector2"),
            SetDeck = Player("SetCurrentDeckServerRpc", Reference),
            CreateStack = Player("CreateCardStackServerRpc",
                $"System.String,{Text}[],System.Boolean,UnityEngine.Vector2,UnityEngine.Quaternion,System.Boolean,System.Boolean"),
            Shuffle = Player("ShuffleServerRpc", Reference),
            Insert = Player("InsertServerRpc", Reference + ",System.Int32,System.String"),
            RemoveAt = Player("RemoveAtServerRpc", Reference + ",System.Int32"),
            AddHand = Player("AddHandServerRpc", "System.String"),
            EditHand = Player("EditHandServerRpc", "System.Int32,System.String,System.Int32,System.Int32,System.String"),
            SpawnCard = Player("SpawnCardInPlayAreaServerRpc",
                "System.String,UnityEngine.Vector3,UnityEngine.Quaternion,System.Boolean,System.Boolean,System.Int32,Unity.Netcode.ServerRpcParams"),
            SpawnCardInZone = Player("SpawnCardInZoneServerRpc",
                Reference + ",Cgs.Play.Multiplayer.CardSpawnParams,Unity.Netcode.ServerRpcParams"),
            CreateDie = Player("CreateDieServerRpc",
                "UnityEngine.Vector2,UnityEngine.Quaternion,System.Int32,System.Int32,UnityEngine.Vector3,Unity.Netcode.ServerRpcParams"),
            CreateCounter = Player("CreateCounterServerRpc",
                "UnityEngine.Vector2,UnityEngine.Quaternion,System.Int32,UnityEngine.Vector3,Unity.Netcode.ServerRpcParams"),
            Restart = Player("RestartServerRpc"),
            Restarted = Player("RestartClientRpc", "Unity.Netcode.ClientRpcParams"),
            Move = Thing("CgsNetPlayable", "UpdatePositionServerRpc", "UnityEngine.Vector2"),
            Turn = Thing("CgsNetPlayable", "UpdateRotationServerRpc", "UnityEngine.Quaternion"),
            Delete = Thing("CgsNetPlayable", "DeleteServerRpc"),
            SetCards = Thing("CardStack", "UpdateCardsServerRpc", Text + "[]"),
            SetTopFaceup = Thing("CardStack", "SetIsTopFaceupServerRpc", "System.Boolean"),
            SetFacedown = Thing("CardModel", "SetIsFacedownServerRpc", "System.Boolean"),
            DieMax = Thing("Die", "UpdateMaxServerRpc", "System.Int32"),
            DieValue = Thing("Die", "UpdateValueServerRpc", "System.Int32"),
            DieColor = Thing("Die", "UpdateColorServerRpc", "UnityEngine.Vector3"),
            CounterValue = Thing("Counter", "UpdateValueServerRpc", "System.Int32"),
            CounterColor = Thing("Counter", "UpdateColorServerRpc", "UnityEngine.Vector3");

        private const string Reference = "Unity.Netcode.NetworkObjectReference",
            Text = "Cgs.CardGameView.Multiplayer.CgsNetString";

        private static uint Player(string method, string parameters = "") =>
            Netcode.Hash($"Cgs.dll / System.Void Cgs.Play.Multiplayer.CgsNetPlayer::{method}({parameters})");

        // All of these also get who has called them.
        private static uint Thing(string type, string method, string parameters = "") => Netcode.Hash(
            $"Cgs.dll / System.Void Cgs.CardGameView.Multiplayer.{type}::{method}({parameters}{(parameters == "" ? "" : ",")}Unity.Netcode.RpcParams)");
    }

    private readonly Netcode _netcode;
    private double _now;
    private ulong _player = ulong.MaxValue;
    private int _echoes, _operations;

    public CgsClient(ILink link) => _netcode = new Netcode(new Transport(link), this);

    public World World { get; } = new();
    public ulong ClientId => _netcode.ClientId;
    public string? Error => _netcode.Error;
    public string GameId { get; private set; } = "";
    public string GameUrl { get; private set; } = "";
    public PlayerObject? Player => World.Find(_player) as PlayerObject;

    /// <summary>Whether it is known which game is played, and which seat this player has.</summary>
    public bool IsReady => GameId != "" && Player != null;

    /// <summary>How many calls of <see cref="Echo"/> the host has answered.</summary>
    public int Echoed { get; private set; }

    public event Action<CgsObject>? Changed;
    public event Action? Restarted;

    public static uint MethodHash(string name) => (uint)typeof(Method).GetField(name)!.GetValue(null)!;

    public void Update(double now)
    {
        _now = now;
        _netcode.Update(now);
    }

    public void Dispose() => _netcode.Dispose();

    // --- Asking the host ---

    private void Ask(uint method, ByteWriter? parameters = null) => _netcode.CallOwned(_player, method, parameters);

    public void SetName(string name) => Ask(Method.UpdateName, new ByteWriter().Text(name));
    public void SetPoints(int points) => Ask(Method.UpdatePoints, new ByteWriter().PackedInt(points));
    public void SetDeck(ulong stack) => Ask(Method.SetDeck, new ByteWriter().U64(stack));
    public void AddHand(string name) => Ask(Method.AddHand, new ByteWriter().Text(name));
    public void Restart() => Ask(Method.Restart);

    /// <summary>Lets the host answer, which it does after all that was asked before.</summary>
    public int Echo()
    {
        Ask(Method.Echo);
        return ++_echoes;
    }

    /// <summary>Puts a card into the first hand, or takes it out. An index of -1 means that it is not there.</summary>
    public void EditHand(string card, int from, int to, IEnumerable<string> before) => Ask(Method.EditHand,
        new ByteWriter().PackedInt(0).Text(card).PackedInt(from).PackedInt(to).Text(string.Join('|', before)));

    public void CreateStack(string name, IReadOnlyList<string> cards, Vector2 position, float rotation, bool isFaceup) =>
        Ask(Method.CreateStack, Texts(new ByteWriter().Text(name), cards).Bool(false).Vector(position).Rotation(rotation)
            .Bool(isFaceup).Bool(false));

    /// <summary>Returns the number of the operation that the new card is going to have.</summary>
    public int CreateCard(string card, Vector2 position, float rotation, bool isFacedown)
    {
        Ask(Method.SpawnCard, new ByteWriter().Text(card).Vector(new Vector3(position, 0)).Rotation(rotation)
            .Bool(isFacedown).Bool(false).PackedInt(++_operations));
        return _operations;
    }

    public int CreateCardInZone(ulong zone, string card, float rotation, bool isFacedown, int index)
    {
        Ask(Method.SpawnCardInZone, new ByteWriter().U64(zone).PlainText(card).Vector(Vector3.Zero).Rotation(rotation)
            .Bool(isFacedown).Bool(false).I32(index).I32(++_operations));
        return _operations;
    }

    public void CreateBoard(string board, Vector2 size, Vector2 position) =>
        Ask(Method.CreateBoard, new ByteWriter().Text(board).Vector(size).Vector(position));

    public void CreateDie(Vector2 position, float rotation, int max, int value, Vector3 color) =>
        Ask(Method.CreateDie, new ByteWriter().Vector(position).Rotation(rotation).PackedInt(max).PackedInt(value).Vector(color));

    public void CreateCounter(Vector2 position, float rotation, int value, Vector3 color) =>
        Ask(Method.CreateCounter, new ByteWriter().Vector(position).Rotation(rotation).PackedInt(value).Vector(color));

    public void Shuffle(ulong stack) => Ask(Method.Shuffle, new ByteWriter().U64(stack));

    public void Insert(ulong stack, int index, string card) =>
        Ask(Method.Insert, new ByteWriter().U64(stack).PackedInt(index).Text(card));

    public void RemoveAt(ulong stack, int index) => Ask(Method.RemoveAt, new ByteWriter().U64(stack).PackedInt(index));

    public void Move(ulong id, Vector2 position) => _netcode.Call(id, Method.Move, new ByteWriter().Vector(position));
    public void Turn(ulong id, float rotation) => _netcode.Call(id, Method.Turn, new ByteWriter().Rotation(rotation));
    public void Delete(ulong id) => _netcode.Call(id, Method.Delete);

    public void SetCards(ulong stack, IReadOnlyList<string> cards) =>
        _netcode.Call(stack, Method.SetCards, Texts(new ByteWriter(), cards));

    public void SetTopFaceup(ulong stack, bool value) =>
        _netcode.Call(stack, Method.SetTopFaceup, new ByteWriter().Bool(value));

    public void SetFacedown(ulong card, bool value) =>
        _netcode.Call(card, Method.SetFacedown, new ByteWriter().Bool(value));

    public void SetDieMax(ulong die, int value) => _netcode.Call(die, Method.DieMax, new ByteWriter().PackedInt(value));
    public void SetDieValue(ulong die, int value) => _netcode.Call(die, Method.DieValue, new ByteWriter().PackedInt(value));

    public void SetDieColor(ulong die, Vector3 color) =>
        _netcode.Call(die, Method.DieColor, new ByteWriter().Vector(color));

    public void SetCounterValue(ulong counter, int value) =>
        _netcode.Call(counter, Method.CounterValue, new ByteWriter().PackedInt(value));

    public void SetCounterColor(ulong counter, Vector3 color) =>
        _netcode.Call(counter, Method.CounterColor, new ByteWriter().Vector(color));

    private static ByteWriter Texts(ByteWriter w, IReadOnlyList<string> texts)
    {
        w.Bool(true).I32(texts.Count);
        foreach (var text in texts)
            w.FixedText(text);
        return w;
    }

    // --- What the host tells ---

    void IGameEvents.OnApproved(ulong clientId)
    {
    }

    void IGameEvents.OnCreated(ObjectInfo info)
    {
        World.Add(info, _now);
        if (!info.IsPlayer || info.Owner != ClientId)
            return;
        _player = info.Id;
        Ask(Method.SelectCardGame);
    }

    void IGameEvents.OnDestroyed(ulong id) => World.Remove(id);

    void IGameEvents.OnOwner(ulong id, ulong owner)
    {
        if (World.Find(id) is { } found)
            found.Owner = owner;
    }

    void IGameEvents.OnVariables(ulong id, IReadOnlyList<(int Index, ByteReader Change)> changes)
    {
        if (World.Change(id, changes) is { } changed)
            Changed?.Invoke(changed);
    }

    void IGameEvents.OnCall(ulong id, uint method, ByteReader parameters)
    {
        if (id != _player)
            return;
        if (method == Method.EchoAnswer)
        {
            Echoed++;
        }
        else if (method == Method.CardGameIs)
        {
            GameId = parameters.Text();
            GameUrl = parameters.Text();
        }
        else if (method == Method.Restarted)
        {
            Restarted?.Invoke();
        }
    }
}
