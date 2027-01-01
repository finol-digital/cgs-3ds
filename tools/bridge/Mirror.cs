// SPDX-License-Identifier: MIT
//
// Keeps the table of the 3DS players and the one of CGS the same. The table of CGS is the one that counts. What a 3DS
// player changes is asked for there, and until the host of the game is known to have done it, what CGS says about the
// same thing is from before, and is not taken over.

using System.Numerics;

namespace Cgs3ds.Bridge;

/// <summary>A player in a game of CGS, as far as the table is concerned.</summary>
public interface ICgsPlayer
{
    World World { get; }
    ulong ClientId { get; }
    string? Error { get; }
    int Echoed { get; }
    int Echo();
    void CreateStack(string name, IReadOnlyList<string> cards, Vector2 position, float rotation, bool isFaceup);
    int CreateCard(string card, Vector2 position, float rotation, bool isFacedown);
    int CreateCardInZone(ulong zone, string card, float rotation, bool isFacedown, int index);
    void CreateBoard(string board, Vector2 size, Vector2 position);
    void CreateDie(Vector2 position, float rotation, int max, int value, Vector3 color);
    void CreateCounter(Vector2 position, float rotation, int value, Vector3 color);
    void Shuffle(ulong stack);
    void Insert(ulong stack, int index, string card);
    void RemoveAt(ulong stack, int index);
    void Move(ulong id, Vector2 position);
    void Turn(ulong id, float rotation);
    void Delete(ulong id);
    void SetCards(ulong stack, IReadOnlyList<string> cards);
    void SetTopFaceup(ulong stack, bool value);
    void SetFacedown(ulong card, bool value);
    void SetDieMax(ulong die, int value);
    void SetDieValue(ulong die, int value);
    void SetDieColor(ulong die, Vector3 color);
    void SetCounterValue(ulong counter, int value);
    void SetCounterColor(ulong counter, Vector3 color);
}

/// <summary>A board of the game, in inches from the middle, with y growing upwards.</summary>
/// <param name="Bit">Of the entry of gameBoardCards that it belongs to.</param>
public sealed record GameBoard(int Bit, string Id, Vector2 Corner, Vector2 Size);

public sealed class Mirror
{
    /// <summary>The number of the connection that the ids of what CGS players made start with.</summary>
    public const uint Connection = 4095;

    public const int IdShift = 20;
    private const float PerInch = 100, Near = 0.005f;
    private const double Settling = 0.12; // several ticks of the host, as it tells changes only with those
    private const double Growing = 0.1; // new things get their values a moment later
    private const double Rolling = 0.5; // a die that rolls shows another number more often than that
    private const int FewCards = 8;

    private static readonly Vector3[] Colors =
        [new(1, 1, 1), new(1, 0, 0), new(0, 1, 0), new(0, 0, 1), new(0.5f, 0.5f, 0.5f)];

    private enum Kind { Card, Stack, Die, Counter }

    /// <summary>An answer that is awaited: first of the host to who has asked, then to who watches the table.</summary>
    private sealed class Wait(ICgsPlayer asked, int echo)
    {
        private ICgsPlayer? _watching;
        private int _watched;
        private double _ends = double.MaxValue;

        public bool IsOver(ICgsPlayer watching, double now)
        {
            if (_watching == null && asked.Error == null && asked.Echoed < echo)
                return false;
            if (_watching != watching)
            {
                _watching = watching;
                _watched = watching.Echo();
                _ends = double.MaxValue;
            }

            if (_ends == double.MaxValue && watching.Echoed >= _watched)
                _ends = now + Settling;
            return now >= _ends;
        }
    }

    /// <summary>A stack, die or counter that is on both tables.</summary>
    private sealed class Thing
    {
        public required uint Id;
        public ulong Object; // in CGS, or 0 until it is there
        public Kind Kind;
        public ICgsPlayer? Maker; // who has asked for it
        public int Operation;
        public long Order;
        public Wait? Wait;
        public object? Asked; // how it was asked for, if it has changed before it was there
        public bool IsGone;
    }

    private sealed class Roll
    {
        public int Number, Changes;
        public double Time;
    }

    private readonly Dictionary<uint, Thing> _things = [];
    private readonly Dictionary<ulong, Thing> _objects = [];
    private readonly Dictionary<ulong, Wait> _leaving = []; // objects that are going to be deleted
    private readonly Dictionary<ulong, Roll> _rolls = [];
    private readonly List<Wait> _waits = [];
    private readonly HashSet<ulong> _shuffled = [];
    private ICgsPlayer? _watching;
    private uint _nextId;
    private long _nextOrder;
    private int _seen = -1;
    private bool _isUnsettled;

    public CtpTable Table { get; private set; } = new();
    public IReadOnlyList<GameBoard> Boards { get; set; } = [];

    /// <summary>Starts with nothing, as at the beginning of a game.</summary>
    public void Clear()
    {
        Table = new CtpTable();
        _things.Clear();
        _objects.Clear();
        _leaving.Clear();
        _rolls.Clear();
        _actions.Clear();
        _waits.Clear();
        _shuffled.Clear();
        _seen = -1;
    }

    /// <summary>Through whom the table of CGS is seen.</summary>
    public void Watch(ICgsPlayer? player)
    {
        _watching = player;
        _seen = -1;
    }

    /// <summary>What a stack is called in CGS, or null if it is not there, or not yet.</summary>
    public ulong? ObjectOf(uint id) => _things.GetValueOrDefault(id) is { Object: not 0 } thing ? thing.Object : null;

    /// <summary>What an object of CGS is called for the 3DS players, or 0.</summary>
    public uint IdOf(ulong thing) => _objects.GetValueOrDefault(thing)?.Id ?? 0;

    // --- Events that the state does not show ---

    private readonly Dictionary<ulong, float> _actions = [];

    public void OnChanged(CgsObject changed, double now)
    {
        if (changed is StackObject { Action.Now: "Shuffled!" } stack)
        {
            // Starts at 1 with each shuffle, and counts down from there
            if (stack.ActionTime.Now > _actions.GetValueOrDefault(stack.Id))
                _shuffled.Add(stack.Id);
            _actions[stack.Id] = stack.ActionTime.Now;
        }
        else if (changed is DieObject die)
        {
            if (!_rolls.TryGetValue(die.Id, out var roll))
                _rolls[die.Id] = roll = new Roll();
            if (roll.Number == die.Number.Now)
                return;
            roll.Number = die.Number.Now;
            roll.Time = now;
            roll.Changes++;
        }
    }

    // --- From CGS ---

    /// <summary>Takes over what has changed in CGS. Returns whether anything did.</summary>
    public bool Pull(uint version, double now, bool isFirst = false)
    {
        if (_watching == null)
            return false;
        var over = _waits.Where(wait => wait.IsOver(_watching, now)).ToHashSet();
        if (over.Count > 0)
        {
            _waits.RemoveAll(over.Contains);
            foreach (var thing in _things.Values.Where(thing => thing.Wait != null && over.Contains(thing.Wait)))
                thing.Wait = null;
            foreach (var (gone, _) in _leaving.Where(leaving => over.Contains(leaving.Value)).ToList())
                _leaving.Remove(gone);
        }
        else if (_seen == _watching.World.Version && !_isUnsettled)
        {
            return false;
        }

        _seen = _watching.World.Version;
        _isUnsettled = false;
        var before = Table;
        Table = Table.Copy();
        MatchNew(now, isFirst);
        foreach (var thing in _things.Values.Where(thing => thing.Wait == null).ToList())
            Take(thing, version, now);
        ArrangeZones(version);
        TakeBoards();
        _shuffled.Clear();
        return CtpTable.Compare(before, Table).Count > 0;
    }

    private static Kind? KindOf(CgsObject thing) => thing switch
    {
        CardObject => Kind.Card,
        StackObject => Kind.Stack,
        DieObject => Kind.Die,
        CounterObject => Kind.Counter,
        _ => null
    };

    private static bool IsComplete(CgsObject thing) => thing switch
    {
        CardObject card => card.Card.Now != "",
        StackObject stack => stack.Cards.Now.Any(card => card != ""),
        DieObject die => die.Max.Now > 0,
        _ => true
    };

    private void MatchNew(double now, bool isFirst)
    {
        foreach (var found in _watching!.World.Objects)
        {
            if (KindOf(found) is not { } kind || _objects.ContainsKey(found.Id) || _leaving.ContainsKey(found.Id))
                continue;
            if (Expected(found, kind) is { } thing)
            {
                thing.Object = found.Id;
                _objects[found.Id] = thing;
                CatchUp(thing);
            }
            else if (!IsComplete(found) || (!isFirst && now - found.Since < Growing))
            {
                _isUnsettled = true;
            }
            else
            {
                var id = (Connection << IdShift) + ++_nextId % (1 << IdShift);
                thing = new Thing { Id = id, Object = found.Id, Kind = kind };
                _things[id] = _objects[found.Id] = thing;
            }
        }
    }

    // The host makes things in the order in which a player has asked for them.
    private Thing? Expected(CgsObject found, Kind kind)
    {
        var expected = _things.Values.Where(thing =>
            thing.Object == 0 && thing.Kind == kind && thing.Maker?.ClientId == found.Creator);
        if (found is CardObject { Operation.Now: { Number: not 0 } operation })
            expected = expected.Where(thing => thing.Operation == operation.Number);
        return expected.MinBy(thing => thing.Order);
    }

    // It may have changed since it was asked for.
    private void CatchUp(Thing thing)
    {
        var asked = thing.Asked;
        thing.Asked = null;
        if (asked == null && !thing.IsGone)
            return;
        var maker = thing.Maker!;
        if (asked is CtpStack oldStack)
            PushStack(maker, thing, oldStack, thing.IsGone ? null : Table.Stack(thing.Id), false);
        else if (asked is CtpItem oldItem)
            PushItem(maker, thing, oldItem, thing.IsGone ? null : Table.Item(thing.Id));
        Await(maker, [thing]);
    }

    private void Take(Thing thing, uint version, double now)
    {
        var found = thing.Object == 0 ? null : _watching!.World.Find(thing.Object);
        if (found == null || !IsComplete(found))
        {
            if (found == null)
                Forget(thing);
            Table.Stacks.RemoveAll(stack => stack.Id == thing.Id);
            Table.Items.RemoveAll(item => item.Id == thing.Id);
            return;
        }

        switch (found)
        {
            case CardObject or StackObject:
                TakeStack(thing, (Playable)found, version);
                break;
            case DieObject or CounterObject:
                TakeItem(thing, (Playable)found, version, now);
                break;
        }
    }

    private void Forget(Thing thing)
    {
        _things.Remove(thing.Id);
        if (thing.Object != 0)
            _objects.Remove(thing.Object);
    }

    private void TakeStack(Thing thing, Playable found, uint version)
    {
        var index = Table.Stacks.FindIndex(stack => stack.Id == thing.Id);
        var old = index < 0 ? new CtpStack { Id = thing.Id } : Table.Stacks[index];
        var (position, rotation, zone) = PlaceOf(found);
        var now = old with { Zone = zone };
        if (zone >= 0 ? index < 0 || old.Zone != zone : Vector2.Distance(new Vector2(old.X, old.Y), position) > Near)
            now = now with { X = position.X, Y = position.Y };
        if (index < 0 || MathF.Abs(MathF.IEEERemainder(old.Rotation - rotation, 360)) > 0.2f)
            now = now with { Rotation = rotation };
        if (found is StackObject stack)
        {
            var isFaceUp = stack.IsTopFaceup.Now;
            var cards = stack.Cards.Now.Where(card => card != "").Reverse().Select(card => new CtpCard(card, isFaceUp))
                .ToArray();
            // CGS only knows the face of the top card
            if (!cards.Select(card => card.Id).SequenceEqual(old.Cards.Select(card => card.Id)) ||
                old.Cards[0].IsFaceUp != isFaceUp)
                now = now with { Cards = cards };
            now = now with { Name = stack.Name.Now };
            if (_shuffled.Contains(stack.Id) && now.Shuffles == old.Shuffles)
                now = now with { Shuffles = (byte)(old.Shuffles + 1) };
        }
        else if (found is CardObject single)
        {
            var card = new CtpCard(single.Card.Now, !single.IsFacedown.Now);
            if (old.Cards.Length != 1 || old.Cards[0] != card)
                now = now with { Cards = [card] };
        }

        if (index < 0)
        {
            Table.Stacks.Add(now with { Version = version });
            return;
        }

        if (now == old)
            return;
        Table.Stacks[index] = now with { Version = version };
        // What somebody moves goes on top of the others
        if (zone < 0 && (now.X != old.X || now.Y != old.Y) && index < Table.Stacks.Count - 1)
            Table.PutAbove(now.Id, Table.Stacks[^1].Id);
    }

    private void TakeItem(Thing thing, Playable found, uint version, double time)
    {
        var index = Table.Items.FindIndex(item => item.Id == thing.Id);
        var old = index < 0 ? new CtpItem { Id = thing.Id } : Table.Items[index];
        var (position, rotation, _) = PlaceOf(found);
        var now = old;
        if (Vector2.Distance(new Vector2(old.X, old.Y), position) > Near)
            now = now with { X = position.X, Y = position.Y };
        if (index < 0 || MathF.Abs(MathF.IEEERemainder(old.Rotation - rotation, 360)) > 0.2f)
            now = now with { Rotation = rotation };
        if (found is DieObject die)
        {
            var sides = Math.Clamp(die.Max.Now, 1, 999);
            var roll = _rolls.GetValueOrDefault(die.Id);
            now = now with { Sides = (short)sides, Color = ColorOf(die.Color.Now) };
            if (roll != null && time - roll.Time < Rolling && index >= 0)
            {
                _isUnsettled = true; // tells the number once it lies still
            }
            else
            {
                now = now with
                {
                    Value = (short)Math.Clamp(die.Number.Now, 1, sides),
                    Rolls = (byte)(old.Rolls + (roll?.Changes > 1 ? 1 : 0))
                };
                _rolls.Remove(die.Id);
            }
        }
        else if (found is CounterObject counter)
        {
            now = now with
            {
                Value = (short)Math.Clamp(counter.Number.Now, -999, 9999), Color = ColorOf(counter.Color.Now)
            };
        }

        if (index < 0 && Table.Items.Count < CtpTable.MaxItems)
            Table.Items.Add(now with { Version = version });
        else if (index >= 0 && now != old)
            Table.Items[index] = now with { Version = version };
    }

    private static byte ColorOf(Vector3 color) =>
        (byte)Enumerable.Range(0, Colors.Length).MinBy(i => Vector3.DistanceSquared(Colors[i], color));

    /// <summary>In inches from the middle with y growing downwards, clockwise degrees, and the number of the zone or -1.</summary>
    private (Vector2 Position, float Rotation, int Zone) PlaceOf(Playable thing)
    {
        var position = thing.Position.Now;
        var rotation = thing.Rotation.Now;
        var number = -1;
        if (_watching!.World.Find(thing.Container.Now) is Playable zone and (ZoneObject or DiceZoneObject))
        {
            var turn = Matrix3x2.CreateRotation(zone.Rotation.Now * MathF.PI / 180);
            position = Vector2.Transform(position, turn) + zone.Position.Now;
            rotation += zone.Rotation.Now;
            if (zone is ZoneObject)
                number = IndexOf(zone);
        }

        position = Vector2.Clamp(position / PerInch, new Vector2(-900), new Vector2(900));
        return (new Vector2(position.X, 0 - position.Y), 0 - MathF.IEEERemainder(rotation, 360), number);
    }

    private int IndexOf(Playable zone)
    {
        var zones = _watching!.World.Zones;
        for (var i = 0; i < zones.Count; i++)
            if (zones[i].Id == zone.Id)
                return i;
        return -1;
    }

    private void ArrangeZones(uint version)
    {
        foreach (var zone in _watching!.World.Zones.OfType<ZoneObject>())
        {
            var number = IndexOf(zone);
            var here = Table.Stacks.Where(stack => stack.Zone == number).ToList();
            if (here.Any(stack => _things[stack.Id].Wait != null))
                continue; // the order there is about to change
            var ordered = zone.Cards.Select(IdOf).Select(id => here.Find(stack => stack.Id == id)).OfType<CtpStack>()
                .ToList();
            if (ordered.Count != here.Count || ordered.SequenceEqual(here))
                continue;
            for (var i = 1; i < ordered.Count; i++)
            {
                var index = Table.Stacks.FindIndex(stack => stack.Id == ordered[i].Id);
                if (index > Table.Stacks.FindIndex(stack => stack.Id == ordered[i - 1].Id))
                    continue;
                Table.Stacks[index] = Table.Stacks[index] with { Version = version };
                Table.PutAbove(ordered[i].Id, ordered[i - 1].Id);
            }
        }
    }

    private void TakeBoards()
    {
        foreach (var board in _watching!.World.Objects.OfType<BoardObject>())
            foreach (var known in Boards.Where(known => known.Id == board.Board.Now))
                Table.Boards |= 1u << known.Bit;
    }

    // --- To CGS ---

    /// <summary>Asks for what a player has changed. The table is the new one from then on.</summary>
    public void Push(ICgsPlayer player, CtpTable to, IReadOnlyList<CtpChange> changes)
    {
        var from = Table;
        Table = to;
        var touched = new List<Thing>();
        // New things first, so that cards are never missing in between
        foreach (var change in changes.OrderBy(change => IsNew(from, change) ? 0 : 1))
        {
            if (change is BoardsChange(var bits))
            {
                PushBoards(player, bits & ~from.Boards);
                continue;
            }

            if (!_things.TryGetValue(change.Id, out var thing))
            {
                if (change is StackGone or ItemGone)
                    continue;
                _things[change.Id] = thing = new Thing { Id = change.Id };
            }

            var isMoved = change is StackChange(_, var parts, _) && parts.HasFlag(StackParts.Order);
            if (change is StackChange or StackGone)
                PushStack(player, thing, from.Stack(change.Id), to.Stack(change.Id), isMoved);
            else
                PushItem(player, thing, from.Item(change.Id), to.Item(change.Id));
            touched.Add(thing);
        }

        if (touched.Count > 0)
            Await(player, touched);
    }

    private static bool IsNew(CtpTable from, CtpChange change) => change switch
    {
        StackChange => from.Stack(change.Id) == null,
        ItemChange => from.Item(change.Id) == null,
        _ => false
    };

    private void Await(ICgsPlayer player, List<Thing> things)
    {
        var wait = new Wait(player, player.Echo());
        _waits.Add(wait);
        foreach (var thing in things)
            thing.Wait = wait;
        foreach (var (gone, old) in _leaving.ToList())
            if (old == s_new)
                _leaving[gone] = wait;
    }

    private static readonly Wait s_new = new(null!, 0); // for what is deleted until the wait is known

    private void PushStack(ICgsPlayer player, Thing thing, CtpStack? from, CtpStack? to, bool isMoved)
    {
        if (from == null)
        {
            if (to != null)
                Create(player, thing, to);
            return;
        }

        if (thing.Object == 0)
        {
            // It is not there yet, so this has to wait
            thing.Asked ??= from;
            thing.IsGone = to == null;
            return;
        }

        if (to == null)
        {
            Delete(player, thing);
            Forget(thing);
            return;
        }

        var isRow = to.Zone >= 0;
        var fits = from.Zone == to.Zone && !(isRow && isMoved) && (thing.Kind == Kind.Stack
            ? !isRow
            : to.Cards.Length == 1 && from.Cards.Length == 1 && from.Cards[0].Id == to.Cards[0].Id);
        if (!fits)
        {
            // CGS has other kinds of objects for single cards and stacks, and makes new ones for cards that change rows
            Delete(player, thing);
            Create(player, thing, to);
            return;
        }

        if (!isRow && (from.X != to.X || from.Y != to.Y))
            player.Move(thing.Object, Inside(thing, to.X, to.Y));
        if (from.Rotation != to.Rotation)
            player.Turn(thing.Object, -to.Rotation - TurnOf(thing));
        if (thing.Kind == Kind.Card)
        {
            if (from.Cards[0].IsFaceUp != to.Cards[0].IsFaceUp)
                player.SetFacedown(thing.Object, !to.Cards[0].IsFaceUp);
            return;
        }

        PushCards(player, thing.Object, from, to);
        if (from.Cards[0].IsFaceUp != to.Cards[0].IsFaceUp)
            player.SetTopFaceup(thing.Object, to.Cards[0].IsFaceUp);
    }

    private static List<string> FromBottom(CtpStack stack) => stack.Cards.Reverse().Select(card => card.Id).ToList();

    private static void PushCards(ICgsPlayer player, ulong stack, CtpStack from, CtpStack to)
    {
        List<string> old = FromBottom(from), now = FromBottom(to);
        if (old.SequenceEqual(now) && from.Shuffles == to.Shuffles)
            return;
        if (from.Shuffles != to.Shuffles && old.Order().SequenceEqual(now.Order()))
        {
            player.Shuffle(stack); // the host decides about the order
            return;
        }

        int start = 0, end = 0;
        while (start < Math.Min(old.Count, now.Count) && old[start] == now[start])
            start++;
        while (end < Math.Min(old.Count, now.Count) - start && old[^(end + 1)] == now[^(end + 1)])
            end++;
        int removed = old.Count - start - end, added = now.Count - start - end;
        if (removed + added > FewCards || removed == old.Count)
        {
            player.SetCards(stack, now);
            return;
        }

        // What others do with the rest of the stack at the same time stays
        for (var i = 0; i < added; i++)
            player.Insert(stack, start + removed + i, now[start + i]);
        for (var i = removed - 1; i >= 0; i--)
            player.RemoveAt(stack, start + i);
    }

    private void Create(ICgsPlayer player, Thing thing, CtpStack stack)
    {
        thing.Kind = stack.Cards.Length == 1 ? Kind.Card : Kind.Stack;
        thing.Maker = player;
        thing.Order = _nextOrder++;
        thing.Object = 0;
        thing.Operation = 0;
        var position = new Vector2(stack.X, -stack.Y) * PerInch;
        var card = stack.Cards[0];
        var zones = _watching?.World.Zones;
        if (thing.Kind == Kind.Stack)
            player.CreateStack(stack.Name, FromBottom(stack), position, -stack.Rotation, card.IsFaceUp);
        else if (stack.Zone >= 0 && stack.Zone < zones?.Count)
            thing.Operation = player.CreateCardInZone(zones[stack.Zone].Id, card.Id,
                -stack.Rotation - zones[stack.Zone].Rotation.Now, !card.IsFaceUp,
                Table.Stacks.TakeWhile(other => other.Id != stack.Id).Count(other => other.Zone == stack.Zone));
        else
            thing.Operation = player.CreateCard(card.Id, position, -stack.Rotation, !card.IsFaceUp);
    }

    private void Delete(ICgsPlayer player, Thing thing)
    {
        player.Delete(thing.Object);
        _objects.Remove(thing.Object);
        _leaving[thing.Object] = s_new;
    }

    // In what the object lies in, if that is not the table itself.
    private Vector2 Inside(Thing thing, float x, float y)
    {
        var position = new Vector2(x, -y) * PerInch;
        return ZoneOf(thing) is not { } zone ? position : Vector2.Transform(position - zone.Position.Now,
            Matrix3x2.CreateRotation(-zone.Rotation.Now * MathF.PI / 180));
    }

    private float TurnOf(Thing thing) => ZoneOf(thing)?.Rotation.Now ?? 0;

    private Playable? ZoneOf(Thing thing) => _watching?.World.Find(thing.Object) is Playable found &&
                                             _watching.World.Find(found.Container.Now) is Playable zone and
                                                 (ZoneObject or DiceZoneObject) ? zone : null;

    private void PushItem(ICgsPlayer player, Thing thing, CtpItem? from, CtpItem? to)
    {
        if (from == null)
        {
            if (to == null)
                return;
            thing.Kind = to.Sides > 0 ? Kind.Die : Kind.Counter;
            thing.Maker = player;
            thing.Order = _nextOrder++;
            var position = new Vector2(to.X, -to.Y) * PerInch;
            var color = Colors[Math.Min(to.Color, Colors.Length - 1)];
            if (to.Sides > 0)
                player.CreateDie(position, -to.Rotation, to.Sides, to.Value, color);
            else
                player.CreateCounter(position, -to.Rotation, to.Value, color);
            return;
        }

        if (thing.Object == 0)
        {
            thing.Asked ??= from;
            thing.IsGone = to == null;
            return;
        }

        if (to == null)
        {
            Delete(player, thing);
            Forget(thing);
            return;
        }

        if (from.X != to.X || from.Y != to.Y)
            player.Move(thing.Object, Inside(thing, to.X, to.Y));
        if (from.Rotation != to.Rotation)
            player.Turn(thing.Object, -to.Rotation - TurnOf(thing));
        var isDie = thing.Kind == Kind.Die;
        if (isDie && from.Sides != to.Sides)
            player.SetDieMax(thing.Object, to.Sides);
        if (isDie && (from.Value != to.Value || from.Sides != to.Sides))
            player.SetDieValue(thing.Object, to.Value);
        else if (from.Value != to.Value)
            player.SetCounterValue(thing.Object, to.Value);
        if (from.Color == to.Color)
            return;
        if (isDie)
            player.SetDieColor(thing.Object, Colors[Math.Min(to.Color, Colors.Length - 1)]);
        else
            player.SetCounterColor(thing.Object, Colors[Math.Min(to.Color, Colors.Length - 1)]);
    }

    private void PushBoards(ICgsPlayer player, uint bits)
    {
        foreach (var board in Boards.Where(board => (bits >> board.Bit & 1) != 0))
            player.CreateBoard(board.Id, board.Size, board.Corner);
    }
}
