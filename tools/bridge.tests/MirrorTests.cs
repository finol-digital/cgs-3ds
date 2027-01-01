// SPDX-License-Identifier: MIT

using System.Numerics;

namespace Cgs3ds.Bridge.Tests;

public sealed class MirrorTests
{
    /// <summary>Does what a host of CGS does with the requests of players, but only when told to.</summary>
    private sealed class Host
    {
        private readonly Queue<Action> _requests = new();
        private ulong _nextId = 100;
        public readonly World World = new();
        public readonly List<string> Log = [];

        public void Ask(string what, Action action)
        {
            Log.Add(what);
            _requests.Enqueue(action);
        }

        public void Work()
        {
            while (_requests.TryDequeue(out var request))
                request();
        }

        public ulong Add(uint prefab, ulong owner, Vector2 position, float rotation, params ByteWriter[] own) =>
            AddIn(ulong.MaxValue, -1, prefab, owner, position, rotation, own);

        public ulong AddIn(ulong container, int index, uint prefab, ulong owner, Vector2 position, float rotation,
            params ByteWriter[] own)
        {
            ByteWriter[] all =
            [
                .. own, new ByteWriter().U64(container), new ByteWriter().Vector(position),
                new ByteWriter().Rotation(rotation), new ByteWriter().Vector(Vector2.One), new ByteWriter().PackedInt(index)
            ];
            World.Add(new ObjectInfo(++_nextId, owner, prefab, false,
                all.Select(value => new ByteReader(value.ToArray())).ToList()), 0);
            return _nextId;
        }

        public ulong AddCard(string card, bool isFacedown = false, ulong owner = 0, int operation = 0,
            Vector2 position = default, ulong zone = ulong.MaxValue, int index = -1) =>
            AddIn(zone, index, Prefabs.Card, owner, position, 0, new ByteWriter().U64(owner).I32(operation),
                new ByteWriter().FixedText(card), new ByteWriter().Bool(isFacedown), new ByteWriter().Bool(false));

        public static ByteWriter List(IReadOnlyList<string> cards)
        {
            var w = new ByteWriter().U16(cards.Count);
            foreach (var card in cards)
                w.FixedText(card);
            return w;
        }

        public ulong AddStack(string name, IReadOnlyList<string> cards, Vector2 position, bool isFaceup, ulong owner = 0,
            float rotation = 0) =>
            Add(Prefabs.Stack, owner, position, rotation, new ByteWriter().FixedText(name), List(cards),
                new ByteWriter().FixedText(""), new ByteWriter().F32(0), new ByteWriter().Bool(false),
                new ByteWriter().Bool(isFaceup));

        public CgsObject Set(ulong id, int index, ByteWriter value) =>
            World.Change(id, [(index, new ByteReader(value.ToArray()))])!;

        public void SetCards(ulong stack, IReadOnlyList<string> cards) =>
            Set(stack, 1, new ByteWriter().U16(1).U8(6).Bytes(List(cards).Span));

        public List<string> Cards(ulong stack) => ((StackObject)World.Find(stack)!).Cards.Now.ToList();

        /// <summary>The number of the position, which comes after what only this kind has.</summary>
        public int PositionOf(ulong id) => World.Find(id)!.Variables.Length - 4;
    }

    private sealed class Player(Host host, ulong id) : ICgsPlayer
    {
        private int _operations, _echoes;
        public World World => host.World;
        public ulong ClientId => id;
        public string? Error => null;
        public int Echoed { get; private set; }

        public int Echo()
        {
            host.Ask("echo", () => Echoed++);
            return ++_echoes;
        }

        public void CreateStack(string name, IReadOnlyList<string> cards, Vector2 position, float rotation, bool isFaceup) =>
            host.Ask("stack", () => host.AddStack(name, cards, position, isFaceup, id, rotation));

        public int CreateCard(string card, Vector2 position, float rotation, bool isFacedown)
        {
            var operation = ++_operations;
            host.Ask("card", () => host.AddCard(card, isFacedown, id, operation, position));
            return operation;
        }

        public int CreateCardInZone(ulong zone, string card, float rotation, bool isFacedown, int index)
        {
            var operation = ++_operations;
            host.Ask("zone " + index, () => host.AddCard(card, isFacedown, id, operation, default, zone, index));
            return operation;
        }

        public void CreateBoard(string board, Vector2 size, Vector2 position) => host.Ask("board " + board, () => { });

        public void CreateDie(Vector2 position, float rotation, int max, int value, Vector3 color) => host.Ask("die",
            () => host.Add(Prefabs.Die, id, position, rotation, new ByteWriter().PackedInt(max), new ByteWriter().PackedInt(value),
                new ByteWriter().Vector(color)));

        public void CreateCounter(Vector2 position, float rotation, int value, Vector3 color) => host.Ask("counter",
            () => host.Add(Prefabs.Counter, id, position, rotation, new ByteWriter().PackedInt(value), new ByteWriter().Vector(color)));

        public void Shuffle(ulong stack) => host.Ask("shuffle", () =>
        {
            var cards = host.Cards(stack);
            cards.Reverse();
            host.SetCards(stack, cards);
        });

        public void Insert(ulong stack, int index, string card) => host.Ask($"insert {index} {card}", () =>
        {
            var cards = host.Cards(stack);
            cards.Insert(index, card);
            host.SetCards(stack, cards);
        });

        public void RemoveAt(ulong stack, int index) => host.Ask($"remove {index}", () =>
        {
            var cards = host.Cards(stack);
            cards.RemoveAt(index);
            host.SetCards(stack, cards);
        });

        public void Move(ulong thing, Vector2 position) => host.Ask("move",
            () => host.Set(thing, host.PositionOf(thing), new ByteWriter().Vector(position)));

        public void Turn(ulong thing, float rotation) => host.Ask("turn",
            () => host.Set(thing, host.PositionOf(thing) + 1, new ByteWriter().Rotation(rotation)));

        public void Delete(ulong thing) => host.Ask("delete", () => host.World.Remove(thing));
        public void SetCards(ulong stack, IReadOnlyList<string> cards) => host.Ask("cards", () => host.SetCards(stack, cards));
        public void SetTopFaceup(ulong stack, bool value) => host.Ask("top", () => host.Set(stack, 5, new ByteWriter().Bool(value)));
        public void SetFacedown(ulong card, bool value) => host.Ask("face", () => host.Set(card, 2, new ByteWriter().Bool(value)));
        public void SetDieMax(ulong die, int value) => host.Ask("max", () => host.Set(die, 0, new ByteWriter().PackedInt(value)));
        public void SetDieValue(ulong die, int value) => host.Ask("value", () => host.Set(die, 1, new ByteWriter().PackedInt(value)));
        public void SetDieColor(ulong die, Vector3 color) => host.Ask("color", () => host.Set(die, 2, new ByteWriter().Vector(color)));
        public void SetCounterValue(ulong counter, int value) => host.Ask("value", () => host.Set(counter, 0, new ByteWriter().PackedInt(value)));
        public void SetCounterColor(ulong counter, Vector3 color) => host.Ask("color", () => host.Set(counter, 1, new ByteWriter().Vector(color)));
    }

    private readonly Host _host = new();
    private readonly Mirror _mirror = new();
    private readonly Player _player, _other;
    private double _now = 10;
    private uint _version = 1;

    public MirrorTests()
    {
        _player = new Player(_host, 1);
        _other = new Player(_host, 2);
        _mirror.Watch(_other);
    }

    private CtpTable Table => _mirror.Table;

    private void Edit(Action<CtpTable> edit)
    {
        var to = Table.Copy();
        edit(to);
        _mirror.Push(_player, to, CtpTable.Compare(Table, to));
    }

    /// <summary>Lets everything arrive everywhere.</summary>
    private void Settle()
    {
        for (var i = 0; i < 20; i++)
        {
            _host.Work();
            _mirror.Pull(++_version, _now += 0.05);
        }
    }

    private static CtpCard[] Cards(string names, bool isFaceUp = true) =>
        names.Split(' ').Select(name => new CtpCard(name, isFaceUp)).ToArray();

    private static string Names(CtpStack stack) => string.Join(' ', stack.Cards.Select(card => card.Id));

    [Fact]
    public void ShowsWhatIsInCgs()
    {
        _host.AddStack("Deck", ["bottom", "middle", "top"], new Vector2(100, 200), false, 0, 90);
        _host.AddCard("a", true, 0, 0, new Vector2(-50, 0));
        Settle();
        var deck = Table.Stacks[0];
        Assert.Equal("top middle bottom", Names(deck));
        Assert.Equal(("Deck", 1f, -2f, -1), (deck.Name, deck.X, deck.Y, deck.Zone));
        Assert.Equal(-90, deck.Rotation, 2);
        Assert.All(deck.Cards, card => Assert.False(card.IsFaceUp));
        Assert.Equal(new CtpCard("a", false), Assert.Single(Table.Stacks[1].Cards));
        _host.World.Remove(101);
        Settle();
        Assert.Single(Table.Stacks);
    }

    [Fact]
    public void MakesWhatPlayersMakeAndKeepsItsId()
    {
        Edit(table =>
        {
            table.Stacks.Add(new CtpStack { Id = 1, X = 1, Y = 2, Name = "Deck", Cards = Cards("c b a", false) });
            table.Stacks.Add(new CtpStack { Id = 2, X = 3, Cards = Cards("x") });
            table.Stacks.Add(new CtpStack { Id = 3, X = 4, Cards = Cards("x") });
            table.Items.Add(new CtpItem { Id = 4, Sides = 6, Value = 2, Color = 1 });
            table.Items.Add(new CtpItem { Id = 5, Value = 20 });
        });
        var before = Table;
        Settle();
        Assert.Empty(CtpTable.Compare(before, Table));
        Assert.Equal(5, _host.World.Objects.Count());
        Assert.Equal(["a", "b", "c"], _host.World.Objects.OfType<StackObject>().Single().Cards.Now);
        Assert.Equal(new Vector2(100, -200), _host.World.Objects.OfType<StackObject>().Single().Position.Now);
    }

    [Fact]
    public void WhatChangesBeforeItIsThereIsCaughtUpWith()
    {
        Edit(table => table.Stacks.Add(new CtpStack { Id = 1, Cards = Cards("x") }));
        Edit(table => table.Stacks[0] = table.Stacks[0] with { X = 5 });
        Edit(table => table.Stacks.Add(new CtpStack { Id = 2, Cards = Cards("y") }));
        Edit(table => table.Stacks.RemoveAt(1));
        Settle();
        Assert.Equal(500, Assert.Single(_host.World.Objects.OfType<CardObject>()).Position.Now.X);
        Assert.Equal(5, Assert.Single(Table.Stacks).X);
    }

    [Fact]
    public void AnOldStateDoesNotOverwriteAnEdit()
    {
        var card = _host.AddCard("a");
        Settle();
        Edit(table => table.Stacks[0] = table.Stacks[0] with { X = 5 });
        _host.Set(card, 2, new ByteWriter().Bool(true)); // another change at the same time
        _mirror.Pull(++_version, _now += 0.05);
        Assert.Equal(5, Table.Stacks[0].X);
        Settle();
        Assert.Equal(5, Table.Stacks[0].X);
        Assert.False(Table.Stacks[0].Cards[0].IsFaceUp);
    }

    [Fact]
    public void DrawingTakesOnlyThatCard()
    {
        var deck = _host.AddStack("", ["a", "b", "c", "d"], default, false);
        Settle();
        _host.Log.Clear();
        Edit(table => table.Stacks[0] = table.Stacks[0] with { Cards = table.Stacks[0].Cards[1..] });
        Assert.Equal(["remove 3", "echo"], _host.Log);
        Edit(table => table.Stacks[0] = table.Stacks[0] with
        {
            Cards = [.. table.Stacks[0].Cards, new CtpCard("z", false)]
        });
        Settle();
        Assert.Equal(["z", "a", "b", "c"], _host.Cards(deck));
        Assert.Equal("c b a z", Names(Table.Stacks[0]));
    }

    // As in CGS, a stack stays one when it has only one card left.
    [Fact]
    public void AStackAndASingleCardAreOfDifferentKinds()
    {
        _host.AddStack("", ["a", "b"], default, true);
        _host.AddCard("x");
        Settle();
        uint stack = Table.Stacks[0].Id, card = Table.Stacks[1].Id;
        Edit(table =>
        {
            table.Stacks[0] = table.Stacks[0] with { Cards = Cards("a") };
            table.Stacks[1] = table.Stacks[1] with { Cards = Cards("b x") };
        });
        Settle();
        Assert.Equal(2, _host.World.Objects.OfType<StackObject>().Count());
        Assert.Equal(2, _host.World.Objects.Count());
        Assert.Equal("a", Names(Table.Stack(stack)!));
        Assert.Equal("b x", Names(Table.Stack(card)!));
    }

    [Fact]
    public void TheHostDecidesHowCardsAreShuffled()
    {
        _host.AddStack("", ["a", "b", "c"], default, false);
        Settle();
        Edit(table => table.Stacks[0] = table.Stacks[0] with { Cards = Cards("b a c", false), Shuffles = 1 });
        Settle();
        Assert.Contains("shuffle", _host.Log);
        Assert.Equal("a b c", Names(Table.Stacks[0]));
    }

    [Fact]
    public void ZonesKeepTheOrderOfTheirCards()
    {
        var zone = _host.Add(Prefabs.Row, 0, new Vector2(0, 300), 0, new ByteWriter().PackedInt(0), new ByteWriter().FixedText(""),
            new ByteWriter().PackedInt(0), new ByteWriter().PackedInt(0), new ByteWriter().F32(0));
        _host.AddCard("a", zone: zone, index: 0);
        _host.AddCard("b", zone: zone, index: 0);
        Settle();
        Assert.Equal(["b", "a"], Table.Stacks.Select(Names));
        Assert.All(Table.Stacks, stack => Assert.Equal((0, -3f), (stack.Zone, stack.Y)));
        Edit(table => table.Stacks.Insert(1, new CtpStack { Id = 1, Zone = 0, Cards = Cards("c") }));
        Assert.Contains("zone 1", _host.Log);
        Settle();
        Assert.Equal(["b", "c", "a"], Table.Stacks.Select(Names));
        Edit(table => table.PutAbove(1, 0)); // to the start of the row
        Settle();
        Assert.Equal(["c", "b", "a"], Table.Stacks.Select(Names));
        Edit(table => table.Stacks[0] = table.Stacks[0] with { Zone = -1, X = 1, Y = 1 });
        Settle();
        Assert.Equal([-1, 0, 0], Table.Stacks.OrderBy(stack => stack.Zone).Select(stack => stack.Zone));
        Assert.Equal(3, _host.World.Objects.OfType<CardObject>().Count());
    }

    [Fact]
    public void ADieThatRollsIsToldOnce()
    {
        var die = _host.Add(Prefabs.Die, 0, default, 0, new ByteWriter().PackedInt(6), new ByteWriter().PackedInt(1),
            new ByteWriter().Vector(Vector3.One));
        Settle();
        var changes = 0;
        for (var i = 0; i < 40; i++)
        {
            if (i < 12)
                _mirror.OnChanged(_host.Set(die, 1, new ByteWriter().PackedInt(i % 6 + 1)), _now);
            changes += _mirror.Pull(++_version, _now += 0.05) ? 1 : 0;
        }

        Assert.Equal(1, changes);
        Assert.Equal((6, 1), (Table.Items[0].Value, Table.Items[0].Rolls));
    }

    [Fact]
    public void DiceAndCountersTurnBothWays()
    {
        Edit(table => table.Items.Add(new CtpItem { Id = 1, Rotation = 30, Sides = 6, Value = 2 }));
        Edit(table => table.Items.Add(new CtpItem { Id = 2, Value = 3 }));
        Settle();
        Edit(table => table.Items[1] = table.Items[1] with { Rotation = -90 });
        Settle();
        var die = Assert.Single(_host.World.Objects.OfType<DieObject>());
        Assert.Equal(-30, die.Rotation.Now, 0.1f);
        Assert.Equal(90, Assert.Single(_host.World.Objects.OfType<CounterObject>()).Rotation.Now, 0.1f);
        _host.Set(die.Id, _host.PositionOf(die.Id) + 1, new ByteWriter().Rotation(45));
        Settle();
        Assert.Equal(-45, Table.Items[0].Rotation, 0.1f);
        Assert.Equal(-90, Table.Items[1].Rotation, 0.1f);
    }

    [Fact]
    public void BoardsAndCountersReachCgs()
    {
        _mirror.Boards = [new GameBoard(0, "one", default, Vector2.One), new GameBoard(1, "two", default, Vector2.One)];
        Edit(table => table.Boards = 2);
        Assert.Contains("board two", _host.Log);
        Assert.DoesNotContain("board one", _host.Log);
        Edit(table => table.Items.Add(new CtpItem { Id = 1, Value = 3 }));
        Settle();
        Edit(table => table.Items[0] = table.Items[0] with { Value = 7, Color = 2 });
        Settle();
        var counter = Assert.Single(_host.World.Objects.OfType<CounterObject>());
        Assert.Equal((7, new Vector3(0, 1, 0)), (counter.Number.Now, counter.Color.Now));
    }
}
