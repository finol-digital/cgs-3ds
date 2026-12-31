// SPDX-License-Identifier: MIT
//
// The table of a game of CGS, as one player sees it. All units are those of CGS: hundredths of an inch from the
// middle, with y growing upwards, and counterclockwise degrees. The last card of a stack is its top.

using System.Numerics;

namespace Cgs3ds.Bridge;

/// <summary>What the kinds of objects of CGS are called in the network.</summary>
public static class Prefabs
{
    public const uint Player = 1075849878, Card = 2659872911, Stack = 3701492064, DiceZone = 1610098201,
        Row = 1180775618, Column = 3867756017, Die = 2103526327, Counter = 1445691892, Board = 3012870734;

    /// <summary>Those that CGS has registered, which the host compares. The board is not one of them.</summary>
    public static readonly uint[] Registered = [Player, Card, Stack, DiceZone, Row, Column, Die, Counter];
}

public abstract class Variable
{
    public abstract void Read(ByteReader r);
    public abstract void ReadChange(ByteReader r);
}

public sealed class Value<T>(Func<ByteReader, T> read, T start) : Variable
{
    public T Now { get; private set; } = start;

    public override void Read(ByteReader r) => Now = read(r);
    public override void ReadChange(ByteReader r) => Now = read(r);
}

public sealed class ValueList<T>(Func<ByteReader, T> read) : Variable
{
    private enum Change : byte { Add, Insert, Remove, RemoveAt, Value, Clear, Full }

    private readonly List<T> _items = [];

    public IReadOnlyList<T> Now => _items;

    public override void Read(ByteReader r)
    {
        _items.Clear();
        for (var i = r.U16(); i > 0; i--)
            _items.Add(read(r));
    }

    public override void ReadChange(ByteReader r)
    {
        for (var i = r.U16(); i > 0; i--)
        {
            var change = (Change)r.U8();
            switch (change)
            {
                case Change.Add:
                    _items.Add(read(r));
                    break;
                case Change.Insert:
                    var at = r.PackedInt();
                    _items.Insert(Math.Clamp(at, 0, _items.Count), read(r));
                    break;
                case Change.Remove:
                    _items.Remove(read(r));
                    break;
                case Change.RemoveAt:
                    at = r.PackedInt();
                    if (at >= 0 && at < _items.Count)
                        _items.RemoveAt(at);
                    break;
                case Change.Value:
                    at = r.PackedInt();
                    var value = read(r);
                    if (at >= 0 && at < _items.Count)
                        _items[at] = value;
                    break;
                case Change.Clear:
                    _items.Clear();
                    break;
                case Change.Full:
                    Read(r);
                    break;
                default:
                    throw new ProtocolException("A list changes in an unknown way");
            }
        }
    }
}

public abstract class CgsObject
{
    public required ulong Id { get; init; }
    public required ulong Creator { get; init; }
    public ulong Owner { get; set; }
    public double Since { get; set; }
    protected internal abstract Variable[] Variables { get; }

    protected static Value<int> Int(int start = 0) => new(r => r.PackedInt(), start);
    protected static Value<bool> Bool() => new(r => r.Bool(), false);
    protected static Value<string> Text() => new(r => r.FixedText(), "");
    protected static Value<ulong> Reference() => new(r => r.U64(), ulong.MaxValue);
}

public abstract class Playable : CgsObject
{
    public readonly Value<ulong> Container = Reference();
    public readonly Value<Vector2> Position = new(r => r.Vector2(), default);
    public readonly Value<float> Rotation = new(r => r.Rotation(), 0);
    public readonly Value<Vector2> Size = new(r => r.Vector2(), default);
    public readonly Value<int> SiblingIndex = Int(-1);

    /// <summary>The variables of the kind come before those that all have.</summary>
    protected Variable[] With(params Variable[] own) => [.. own, Container, Position, Rotation, Size, SiblingIndex];
}

public sealed class CardObject : Playable
{
    /// <summary>Which request of which player has made this card, or 0 for none.</summary>
    public readonly Value<(ulong Player, int Number)> Operation = new(r => (r.U64(), r.I32()), default);

    public readonly Value<string> Card = Text();
    public readonly Value<bool> IsFacedown = Bool();
    public readonly Value<bool> IsShared = Bool();
    protected internal override Variable[] Variables => field ??= With(Operation, Card, IsFacedown, IsShared);
}

public sealed class StackObject : Playable
{
    public readonly Value<string> Name = Text();
    public readonly ValueList<string> Cards = new(r => r.FixedText());
    public readonly Value<string> Action = Text();
    public readonly Value<float> ActionTime = new(r => r.F32(), 0);
    public readonly Value<bool> IsDeckShared = Bool();
    public readonly Value<bool> IsTopFaceup = Bool();

    protected internal override Variable[] Variables =>
        field ??= With(Name, Cards, Action, ActionTime, IsDeckShared, IsTopFaceup);
}

public sealed class ZoneObject : Playable
{
    public readonly Value<int> Kind = Int();
    public readonly Value<string> Name = Text();
    public readonly Value<int> Face = Int();
    public readonly Value<int> Action = Int();
    public readonly Value<float> CardRotation = new(r => r.F32(), 0);

    /// <summary>The cards in it, in their order.</summary>
    public readonly List<ulong> Cards = [];

    protected internal override Variable[] Variables => field ??= With(Kind, Name, Face, Action, CardRotation);
}

public sealed class DiceZoneObject : Playable
{
    protected internal override Variable[] Variables => field ??= With();
}

public sealed class DieObject : Playable
{
    public readonly Value<int> Max = Int();
    public readonly Value<int> Number = Int();
    public readonly Value<Vector3> Color = new(r => r.Vector3(), Vector3.One);
    protected internal override Variable[] Variables => field ??= With(Max, Number, Color);
}

public sealed class CounterObject : Playable
{
    public readonly Value<int> Number = Int();
    public readonly Value<Vector3> Color = new(r => r.Vector3(), Vector3.One);
    protected internal override Variable[] Variables => field ??= With(Number, Color);
}

public sealed class BoardObject : Playable
{
    public readonly Value<string> Board = Text();
    protected internal override Variable[] Variables => field ??= With(Board);
}

public sealed class PlayerObject : CgsObject
{
    public readonly Value<string> Name = Text();
    public readonly Value<int> Points = Int();
    public readonly Value<ulong> Deck = Reference();
    public readonly Value<bool> IsDeckShared = Bool();
    public readonly ValueList<ulong> Stacks = new(r => r.U64());
    public readonly Value<int> CurrentHand = Int();
    public readonly Value<int> Seat = Int();
    public readonly ValueList<string> Hands = new(r => r.FixedText(4096));
    public readonly ValueList<string> HandNames = new(r => r.FixedText());

    protected internal override Variable[] Variables =>
        field ??= [Name, Points, Deck, IsDeckShared, Stacks, CurrentHand, Seat, Hands, HandNames];

    public IEnumerable<int> HandCounts => Hands.Now.Select(hand => hand.Count(letter => letter == '|'));
}

public sealed class World
{
    private readonly SortedDictionary<ulong, CgsObject> _objects = [];

    public IEnumerable<CgsObject> Objects => _objects.Values;
    public IEnumerable<PlayerObject> Players => _objects.Values.OfType<PlayerObject>();

    /// <summary>All zones in the order of the game's file, which is the one CGS makes them in.</summary>
    public IReadOnlyList<Playable> Zones =>
        _objects.Values.Where(thing => thing is ZoneObject or DiceZoneObject).Cast<Playable>().ToList();

    /// <summary>Counts all changes.</summary>
    public int Version { get; private set; }

    public CgsObject? Find(ulong id) => _objects.GetValueOrDefault(id);

    public CgsObject? Add(ObjectInfo info, double now)
    {
        CgsObject? made = info.Prefab switch
        {
            Prefabs.Player => new PlayerObject { Id = info.Id, Creator = info.Owner },
            Prefabs.Card => new CardObject { Id = info.Id, Creator = info.Owner },
            Prefabs.Stack => new StackObject { Id = info.Id, Creator = info.Owner },
            Prefabs.Row or Prefabs.Column => new ZoneObject { Id = info.Id, Creator = info.Owner },
            Prefabs.DiceZone => new DiceZoneObject { Id = info.Id, Creator = info.Owner },
            Prefabs.Die => new DieObject { Id = info.Id, Creator = info.Owner },
            Prefabs.Counter => new CounterObject { Id = info.Id, Creator = info.Owner },
            Prefabs.Board => new BoardObject { Id = info.Id, Creator = info.Owner },
            _ => null // the play area itself
        };
        if (made == null)
            return null;
        if (info.Variables.Count < made.Variables.Length)
            throw new ProtocolException("The host has a version of CGS from before 1.175");
        made.Owner = info.Owner;
        made.Since = now;
        for (var i = 0; i < made.Variables.Length; i++)
            if (info.Variables[i].Remaining > 0)
                made.Variables[i].Read(info.Variables[i]);
        Remove(info.Id);
        _objects[info.Id] = made;
        if (made is CardObject card)
            PutInZone(card);
        Version++;
        return made;
    }

    public CgsObject? Remove(ulong id)
    {
        if (!_objects.Remove(id, out var gone))
            return null;
        foreach (var zone in _objects.Values.OfType<ZoneObject>())
            zone.Cards.Remove(id);
        Version++;
        return gone;
    }

    public CgsObject? Change(ulong id, IReadOnlyList<(int Index, ByteReader Change)> changes)
    {
        if (!_objects.TryGetValue(id, out var changed))
            return null;
        bool isPlaced = false, isElsewhere = false;
        foreach (var (index, change) in changes)
        {
            if (index >= changed.Variables.Length)
                continue;
            var variable = changed.Variables[index];
            variable.ReadChange(change);
            isElsewhere |= changed is CardObject card && variable == card.Container;
            isPlaced |= changed is CardObject placed && variable == placed.SiblingIndex;
        }

        if (isElsewhere || isPlaced)
            PutInZone((CardObject)changed);
        Version++;
        return changed;
    }

    // Each card says at which place it was put, but that is not updated when others are put before it.
    private void PutInZone(CardObject card)
    {
        foreach (var zone in _objects.Values.OfType<ZoneObject>())
            if (zone.Id != card.Container.Now)
                zone.Cards.Remove(card.Id);
        if (Find(card.Container.Now) is not ZoneObject into)
            return;
        var isNew = !into.Cards.Remove(card.Id);
        var index = card.SiblingIndex.Now;
        into.Cards.Insert(index < 0 || (index >= into.Cards.Count && isNew) ? into.Cards.Count
            : Math.Min(index, into.Cards.Count), card.Id);
    }

    public void Changed() => Version++;
}
