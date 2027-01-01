// SPDX-License-Identifier: MIT

namespace Cgs3ds.Bridge.Tests;

public sealed class TableTests
{
    // The example of protocol/README.md.
    [Fact]
    public void WritesTheExample()
    {
        var stack = new CtpStack
        {
            Id = 1 << 20 | 1, X = 1, Y = -2, Name = "Pile", Cards = [new CtpCard("10_of_clubs", true)]
        };
        var change = Assert.Single(CtpTable.Compare(new CtpTable(), new CtpTable { Stacks = [stack] }));
        var w = new ByteWriter();
        CtpTable.Write(w, change, new CardNumbers());
        Assert.Equal(("01 01001000 0f 0000803f 000000c0 00000000 ff000004 50696c65 0100 ffff " +
                      "0b31305f6f665f636c756273 00000000").Replace(" ", ""), Convert.ToHexStringLower(w.Span));
    }

    [Fact]
    public void ChangesMakeOneTableIntoTheOther()
    {
        var random = new Random(2);
        CardNumbers writing = new(), reading = new();
        CtpTable from = new(), copy = new();
        uint id = 0;
        for (var round = 0; round < 2000; round++)
        {
            var to = from.Copy();
            for (var i = random.Next(5); i > 0; i--)
                Mutate(random, to, ref id);
            var w = new ByteWriter();
            foreach (var change in CtpTable.Compare(from, to))
                CtpTable.Write(w, change, writing);
            var r = new ByteReader(w.ToArray());
            while (r.Remaining > 0)
                Assert.True(copy.Apply(CtpTable.Read(r, reading), 0));
            Assert.Empty(CtpTable.Compare(to, copy));
            Assert.Equal(to.Stacks.Select(stack => stack.Id), copy.Stacks.Select(stack => stack.Id));
            Assert.Equal(to.Boards, copy.Boards);
            from = to;
        }
    }

    private static void Mutate(Random random, CtpTable table, ref uint id)
    {
        CtpCard[] Cards() => Enumerable.Range(0, random.Next(1, 6))
            .Select(_ => new CtpCard("card" + random.Next(50), random.Next(2) == 0)).ToArray();
        var index = random.Next(table.Stacks.Count + 1);
        switch (random.Next(8))
        {
            case 0 or 1:
                table.Stacks.Insert(index, new CtpStack { Id = ++id, X = random.Next(9), Cards = Cards(), Name = "New" });
                break;
            case 2 when index < table.Stacks.Count:
                table.Stacks.RemoveAt(index);
                break;
            case 3 when index < table.Stacks.Count:
                table.Stacks[index] = table.Stacks[index] with { X = random.Next(9), Rotation = 90 };
                break;
            case 4 when index < table.Stacks.Count:
                table.Stacks[index] = table.Stacks[index] with { Cards = Cards(), Holder = 3 };
                break;
            case 5 when index < table.Stacks.Count:
                table.PutAbove(table.Stacks[index].Id, table.Stacks[random.Next(table.Stacks.Count)].Id);
                break;
            case 6 when table.Items.Count < CtpTable.MaxItems:
                table.Items.Add(new CtpItem { Id = ++id, Rotation = random.Next(-359, 360), Sides = 6, Value = (short)random.Next(1, 7) });
                break;
            case 7 when table.Items.Count > 0:
                table.Items.RemoveAt(random.Next(table.Items.Count));
                table.Boards |= 1u << random.Next(32);
                break;
        }
    }

    [Fact]
    public void RefusesWhatMakesNoSense()
    {
        var cards = new CardNumbers();
        Assert.Throws<ProtocolException>(() => CtpTable.Read(new ByteReader(new byte[] { 9, 1, 0, 0, 0 }), cards));
        Assert.Throws<ProtocolException>(() => CtpTable.Read(new ByteReader(new byte[] { 2, 0, 0, 0, 0 }), cards));
        Assert.Throws<ProtocolException>(() => CtpTable.Read(new ByteReader(new ByteWriter().U8(1).U32(1).U8(4).U16(1)
            .U16(3).ToArray()), cards));
        Assert.Throws<ProtocolException>(() => CtpTable.Read(new ByteReader(new ByteWriter().U8(1).U32(1).U8(1)
            .F32(float.NaN).F32(0).F32(0).ToArray()), cards));
    }
}
