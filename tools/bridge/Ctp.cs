// SPDX-License-Identifier: MIT
//
// The CGS Table Protocol (protocol/README.md): how the tables of 3DS players and the changes to them are written.

namespace Cgs3ds.Bridge;

public enum FrameType : byte
{
    Hello = 1, Join, Profile, Edit, Restart, Ping,
    Welcome = 65, Refused, Changes, Answer, Players, Restarted, Pong, Closed
}

public readonly record struct CtpCard(string Id, bool IsFaceUp);

/// <summary>A stack of cards. It is never changed, only replaced, and so are its cards.</summary>
public sealed record CtpStack
{
    public uint Id { get; init; }
    public float X { get; init; }
    public float Y { get; init; }
    public float Rotation { get; init; }
    public int Zone { get; init; } = -1;
    public byte Holder { get; init; }
    public byte Shuffles { get; init; }
    public string Name { get; init; } = "";

    /// <summary>From the top.</summary>
    public CtpCard[] Cards { get; init; } = [];

    /// <summary>When it last changed.</summary>
    public uint Version { get; init; }
}

/// <summary>A die, or a counter if it has no sides.</summary>
public sealed record CtpItem
{
    public uint Id { get; init; }
    public float X { get; init; }
    public float Y { get; init; }
    public float Rotation { get; init; }
    public short Sides { get; init; }
    public short Value { get; init; }
    public byte Color { get; init; }
    public byte Rolls { get; init; }
    public byte Holder { get; init; }
    public uint Version { get; init; }
}

public sealed record CtpPlayer(string Name, int Points, int Hand, int Held, uint Deck)
{
    public void Write(ByteWriter w) => w.ShortText(Name, 31).I32(Points).U16(Hand).U16(Held).U32(Deck);
    public static CtpPlayer Read(ByteReader r) => new(r.ShortText(), r.I32(), r.U16(), r.U16(), r.U32());
}

[Flags]
public enum StackParts : byte { Place = 1, Look = 2, Cards = 4, Order = 8, All = 15 }

public abstract record CtpChange(uint Id);

/// <param name="Stack">Only the parts are set.</param>
/// <param name="Below">The stack just underneath, or 0.</param>
public sealed record StackChange(CtpStack Stack, StackParts Parts, uint Below) : CtpChange(Stack.Id);

public sealed record StackGone(uint Id) : CtpChange(Id);

public sealed record ItemChange(CtpItem Item) : CtpChange(Item.Id);

public sealed record ItemGone(uint Id) : CtpChange(Id);

public sealed record BoardsChange(uint Boards) : CtpChange(0);

/// <summary>The numbers that one direction of a connection uses for cards.</summary>
public sealed class CardNumbers
{
    private const int New = 0x7FFF, FaceUp = 0x8000;
    private readonly Dictionary<string, int> _numbers = [];
    private readonly List<string> _cards = [];

    public void Write(ByteWriter w, CtpCard card)
    {
        var face = card.IsFaceUp ? FaceUp : 0;
        if (_numbers.TryGetValue(card.Id, out var number))
        {
            w.U16(number | face);
            return;
        }

        _numbers[card.Id] = _numbers.Count;
        w.U16(New | face).ShortText(card.Id);
    }

    public CtpCard Read(ByteReader r)
    {
        int value = r.U16(), number = value & New;
        if (number == New)
        {
            _cards.Add(r.ShortText());
            number = _cards.Count - 1;
        }

        return number < _cards.Count ? new CtpCard(_cards[number], (value & FaceUp) != 0)
            : throw new ProtocolException("A card is not known");
    }
}

public sealed class CtpTable
{
    public const int MaxCards = 1000, MaxItems = 64;
    private const float MaxPosition = 1000;

    /// <summary>From the bottommost to the topmost.</summary>
    public List<CtpStack> Stacks { get; init; } = [];

    public List<CtpItem> Items { get; init; } = [];
    public uint Boards { get; set; }

    public CtpTable Copy() => new() { Stacks = [.. Stacks], Items = [.. Items], Boards = Boards };
    public CtpStack? Stack(uint id) => Stacks.Find(stack => stack.Id == id);
    public CtpItem? Item(uint id) => Items.Find(item => item.Id == id);
    public int CardCount => Stacks.Sum(stack => stack.Cards.Length);

    // --- Differences ---

    private static StackParts Differences(CtpStack a, CtpStack b)
    {
        StackParts parts = 0;
        if (ReferenceEquals(a, b))
            return parts;
        // Where cards are in a zone follows from their order
        if (a.Rotation != b.Rotation || ((a.Zone < 0 || b.Zone < 0) && (a.X != b.X || a.Y != b.Y)))
            parts |= StackParts.Place;
        if (a.Zone != b.Zone || a.Holder != b.Holder || a.Shuffles != b.Shuffles || a.Name != b.Name)
            parts |= StackParts.Look;
        if (!a.Cards.AsSpan().SequenceEqual(b.Cards))
            parts |= StackParts.Cards;
        return parts;
    }

    /// <summary>What makes one table into the other.</summary>
    public static List<CtpChange> Compare(CtpTable from, CtpTable to)
    {
        var changes = new List<CtpChange>();
        var before = new Dictionary<uint, int>();
        for (var i = 0; i < from.Stacks.Count; i++)
            before[from.Stacks[i].Id] = i;
        var after = to.Stacks.Select(stack => stack.Id).ToHashSet();
        changes.AddRange(from.Stacks.Where(stack => !after.Contains(stack.Id)).Select(stack => new StackGone(stack.Id)));
        var staying = Staying(to.Stacks, before);
        for (var i = 0; i < to.Stacks.Count; i++)
        {
            var stack = to.Stacks[i];
            var parts = before.TryGetValue(stack.Id, out var old) ? Differences(from.Stacks[old], stack) : StackParts.All;
            if (!staying.Contains(i))
                parts |= StackParts.Order;
            if (parts != 0)
                changes.Add(new StackChange(stack, parts, i > 0 ? to.Stacks[i - 1].Id : 0));
        }

        changes.AddRange(from.Items.Where(item => to.Item(item.Id) == null).Select(item => new ItemGone(item.Id)));
        changes.AddRange(to.Items.Where(item => from.Item(item.Id) is not { } old ||
                                                old with { Version = item.Version } != item)
            .Select(item => new ItemChange(item)));
        if ((to.Boards & ~from.Boards) != 0)
            changes.Add(new BoardsChange(to.Boards));
        return changes;
    }

    // The most stacks whose order has not changed, so that only the others have to move.
    private static HashSet<int> Staying(List<CtpStack> stacks, Dictionary<uint, int> before)
    {
        var last = new List<int>();
        var previous = new int[stacks.Count];
        int Before(int i) => before.GetValueOrDefault(stacks[i].Id, -1);
        for (var i = 0; i < stacks.Count; i++)
        {
            if (Before(i) < 0)
                continue;
            int low = 0, high = last.Count;
            while (low < high)
            {
                var middle = (low + high) / 2;
                if (Before(last[middle]) < Before(i))
                    low = middle + 1;
                else
                    high = middle;
            }

            previous[i] = low > 0 ? last[low - 1] : -1;
            if (low == last.Count)
                last.Add(i);
            else
                last[low] = i;
        }

        var staying = new HashSet<int>();
        for (var i = last.Count > 0 ? last[^1] : -1; i >= 0; i = previous[i])
            staying.Add(i);
        return staying;
    }

    // --- Writing and reading ---

    public static void Write(ByteWriter w, CtpChange change, CardNumbers cards)
    {
        switch (change)
        {
            case StackChange(var stack, var parts, var below):
                w.U8(1).U32(stack.Id).U8((byte)parts);
                if (parts.HasFlag(StackParts.Place))
                    w.F32(stack.X).F32(stack.Y).F32(stack.Rotation % 360);
                if (parts.HasFlag(StackParts.Look))
                    w.U8(stack.Zone).U8(stack.Holder).U8(stack.Shuffles).ShortText(stack.Name, 63);
                if (parts.HasFlag(StackParts.Cards))
                {
                    w.U16(stack.Cards.Length);
                    foreach (var card in stack.Cards)
                        cards.Write(w, card);
                }

                if (parts.HasFlag(StackParts.Order))
                    w.U32(below);
                break;
            case StackGone:
                w.U8(2).U32(change.Id);
                break;
            case ItemChange(var item):
                w.U8(3).U32(item.Id).F32(item.X).F32(item.Y).F32(item.Rotation % 360).U16(item.Sides).U16(item.Value).U8(item.Color)
                    .U8(item.Rolls).U8(item.Holder);
                break;
            case ItemGone:
                w.U8(4).U32(change.Id);
                break;
            case BoardsChange(var boards):
                w.U8(5).U32(boards);
                break;
        }
    }

    private static float ReadNumber(ByteReader r, float limit)
    {
        var value = r.F32();
        return MathF.Abs(value) <= limit ? value : throw new ProtocolException("A number is too big");
    }

    public static CtpChange Read(ByteReader r, CardNumbers cards)
    {
        var kind = r.U8();
        if (kind == 5)
            return new BoardsChange(r.U32());
        var id = r.U32();
        if (id == 0)
            throw new ProtocolException("An id is missing");
        switch (kind)
        {
            case 1:
                var parts = (StackParts)r.U8();
                var stack = new CtpStack { Id = id };
                if (parts.HasFlag(StackParts.Place))
                    stack = stack with
                    {
                        X = ReadNumber(r, MaxPosition), Y = ReadNumber(r, MaxPosition), Rotation = ReadNumber(r, 360)
                    };
                if (parts.HasFlag(StackParts.Look))
                    stack = stack with { Zone = (sbyte)r.U8(), Holder = r.U8(), Shuffles = r.U8(), Name = r.ShortText() };
                if (parts.HasFlag(StackParts.Cards))
                {
                    int count = r.U16();
                    if (count is 0 or > MaxCards)
                        throw new ProtocolException("A stack has a wrong number of cards");
                    var list = new CtpCard[count];
                    for (var i = 0; i < count; i++)
                        list[i] = cards.Read(r);
                    stack = stack with { Cards = list };
                }

                return new StackChange(stack, parts, parts.HasFlag(StackParts.Order) ? r.U32() : 0);
            case 2:
                return new StackGone(id);
            case 3:
                return new ItemChange(new CtpItem
                {
                    Id = id, X = ReadNumber(r, MaxPosition), Y = ReadNumber(r, MaxPosition),
                    Rotation = ReadNumber(r, 360), Sides = r.I16(), Value = r.I16(), Color = r.U8(), Rolls = r.U8(), Holder = r.U8()
                });
            case 4:
                return new ItemGone(id);
            default:
                throw new ProtocolException("A change is of an unknown kind");
        }
    }

    // --- Applying ---

    /// <summary>Returns false if it does not fit.</summary>
    public bool Apply(CtpChange change, uint version)
    {
        switch (change)
        {
            case StackChange stack:
                return ApplyStack(stack, version);
            case StackGone:
                return Stacks.RemoveAll(stack => stack.Id == change.Id) > 0;
            case ItemChange(var item):
                var index = Items.FindIndex(old => old.Id == item.Id);
                if (index < 0 && (Items.Count == MaxItems || Stack(item.Id) != null))
                    return false;
                if (index < 0)
                    Items.Add(item with { Version = version });
                else
                    Items[index] = item with { Version = version };
                return true;
            case ItemGone:
                return Items.RemoveAll(item => item.Id == change.Id) > 0;
            case BoardsChange(var boards):
                Boards |= boards;
                return true;
            default:
                return false;
        }
    }

    private bool ApplyStack(StackChange change, uint version)
    {
        var (from, parts, below) = change;
        var index = Stacks.FindIndex(stack => stack.Id == from.Id);
        if (index < 0)
        {
            if (parts != StackParts.All || Item(from.Id) != null)
                return false;
            Stacks.Add(from);
            index = Stacks.Count - 1;
        }

        var stack = Stacks[index] with { Version = version };
        if (parts.HasFlag(StackParts.Place))
            stack = stack with { X = from.X, Y = from.Y, Rotation = from.Rotation };
        if (parts.HasFlag(StackParts.Look))
            stack = stack with { Zone = from.Zone, Holder = from.Holder, Shuffles = from.Shuffles, Name = from.Name };
        if (parts.HasFlag(StackParts.Cards))
            stack = stack with { Cards = from.Cards };
        Stacks[index] = stack;
        if (parts.HasFlag(StackParts.Order))
            PutAbove(stack.Id, below);
        return stack.Zone < 0 || stack.Cards.Length == 1;
    }

    /// <summary>Puts a stack just above another one, or below all if that is 0. On top if that one is gone.</summary>
    public void PutAbove(uint id, uint below)
    {
        var index = Stacks.FindIndex(stack => stack.Id == id);
        var stack = Stacks[index];
        Stacks.RemoveAt(index);
        var under = below == 0 ? -1 : Stacks.FindIndex(other => other.Id == below);
        Stacks.Insert(below != 0 && under < 0 ? Stacks.Count : under + 1, stack);
    }
}
