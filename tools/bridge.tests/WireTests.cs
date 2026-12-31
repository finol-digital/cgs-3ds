// SPDX-License-Identifier: MIT

using System.Security.Cryptography;

namespace Cgs3ds.Bridge.Tests;

public sealed class WireTests
{
    [Fact]
    public void PackedNumbersComeBack()
    {
        ulong[] numbers = [0, 1, 31, 32, 63, 64, 8191, 8192, 0xFFFF, 0x1FFFFFFF, 0x20000000, uint.MaxValue, 1UL << 59, 1UL << 60, ulong.MaxValue];
        foreach (var number in numbers)
        {
            var w = new ByteWriter().Packed16((ushort)number).Packed32((uint)number).Packed64(number)
                .PackedInt((int)number);
            var r = new ByteReader(w.ToArray());
            Assert.Equal((ushort)number, r.Packed16());
            Assert.Equal((uint)number, r.Packed32());
            Assert.Equal(number, r.Packed64());
            Assert.Equal((int)number, r.PackedInt());
            Assert.Equal(0, r.Remaining);
        }
    }

    [Fact]
    public void TextsAndRotationsComeBack()
    {
        var w = new ByteWriter().Text("Zoë").FixedText("Zoë").FixedText(new string('é', 40)).ShortText("Zoë").Rotation(-90);
        var r = new ByteReader(w.ToArray());
        Assert.Equal("Zoë", r.Text());
        Assert.Equal("Zoë", r.FixedText());
        Assert.Equal(new string('é', 30), r.FixedText());
        Assert.Equal("Zoë", r.ShortText());
        Assert.Equal(-90, r.Rotation(), 3);
        Assert.Throws<ProtocolException>(() => r.U8());
    }

    // The numbers as they are in a build of CGS.
    [Theory]
    [InlineData("SelectCardGame", 2087640408)]
    [InlineData("CardGameIs", 3541190128)]
    [InlineData("UpdateName", 806017389)]
    [InlineData("UpdatePoints", 800238650)]
    [InlineData("Echo", 2482641741)]
    [InlineData("EchoAnswer", 1073365629)]
    [InlineData("CreateBoard", 2692744495)]
    [InlineData("SetDeck", 2548527354)]
    [InlineData("CreateStack", 971146432)]
    [InlineData("Shuffle", 2817478053)]
    [InlineData("Insert", 1079058805)]
    [InlineData("RemoveAt", 3575245076)]
    [InlineData("AddHand", 4083031426)]
    [InlineData("EditHand", 3790911846)]
    [InlineData("SpawnCard", 3031619691)]
    [InlineData("SpawnCardInZone", 2021591493)]
    [InlineData("CreateDie", 1992038073)]
    [InlineData("CreateCounter", 2361443002)]
    [InlineData("Restart", 3273649603)]
    [InlineData("Restarted", 473758107)]
    [InlineData("Move", 1889380438)]
    [InlineData("Turn", 2053400666)]
    [InlineData("Delete", 469038217)]
    [InlineData("SetCards", 556989197)]
    [InlineData("SetTopFaceup", 1633184146)]
    [InlineData("SetFacedown", 3012668706)]
    [InlineData("DieMax", 694463309)]
    [InlineData("DieValue", 3955120566)]
    [InlineData("DieColor", 3944795748)]
    [InlineData("CounterValue", 3716275408)]
    [InlineData("CounterColor", 2894929949)]
    public void MethodsAreCalledAsInCgs(string name, uint number) => Assert.Equal(number, CgsClient.MethodHash(name));

    [Fact]
    public void TheSettingsAreThoseOfCgs() =>
        Assert.Equal(7310476091109388134UL, Netcode.SettingsHash(Prefabs.Registered));

    [Fact]
    public void ListsFollowTheirChanges()
    {
        var list = new ValueList<int>(r => r.I32());
        list.Read(new ByteReader(new ByteWriter().U16(2).I32(5).I32(6).ToArray()));
        list.ReadChange(new ByteReader(new ByteWriter().U16(4)
            .U8(0).I32(7) // add
            .U8(1).PackedInt(0).I32(4) // insert
            .U8(3).PackedInt(1) // remove at
            .U8(4).PackedInt(1).I32(9).ToArray())); // set
        Assert.Equal([4, 9, 7], list.Now);
        list.ReadChange(new ByteReader(new ByteWriter().U16(2).U8(5).U8(0).I32(1).ToArray()));
        Assert.Equal([1], list.Now);
    }

    [Fact]
    public void TheRelayGetsASignedRequest()
    {
        byte[] key = [1, 2, 3];
        var ticket = new RelayTicket(new Uri("wss://localhost"), new byte[16], [9, 8, 7], [], key);
        var message = RelayLink.BindMessage(ticket, 0x0102);
        Assert.Equal(4 + 1 + 2 + 1 + 255 + 32, message.Length);
        Assert.Equal([0xDA, 0x72, 0, 0, 0, 2, 1, 255, 9, 8, 7, 0], message[..12]);
        byte[] signed = [0xDA, 0x72, 0, 0, 0, .. message[5..^32]];
        Assert.Equal(HMACSHA256.HashData(key, signed), message[^32..]);
    }

    [Fact]
    public void BoardsAreCountedAsOnThe3ds()
    {
        const string game = """
            { "gameBoardCards": [ { "card": "a", "boards": [
                { "id": "one", "offsetMin": { "x": -1, "y": 2 }, "size": { "x": 3, "y": 4 } },
                { "id": "empty", "offsetMin": { "x": 0, "y": 0 }, "size": { "x": 0, "y": 0 } } ] },
              { "card": "b", "boards": [ { "id": "two", "offsetMin": { "x": 0, "y": 0 }, "size": { "x": 1, "y": 1 } } ] } ] }
            """;
        var boards = GameFile.ReadBoards(game);
        Assert.Equal(["one", "two"], boards.Select(board => board.Id));
        Assert.Equal([0, 1], boards.Select(board => board.Bit));
        Assert.Equal(new System.Numerics.Vector2(-1, 2), boards[0].Corner);
    }
}

public sealed class TransportTests
{
    /// <summary>Joins two transports. Each of them takes the other one for the host.</summary>
    private sealed class Wire(Random random, double loss) : ILink
    {
        private readonly List<byte[]> _packets = [];
        private byte[] _token = [];
        public Wire Other = null!;
        public int Overhead => 0;
        public bool IsReady => true;
        public string? Error => null;

        public void Update(double now)
        {
        }

        public void Send(ReadOnlySpan<byte> packet)
        {
            if (packet.StartsWith("UTP"u8))
            {
                _token = packet[5..].ToArray();
                _packets.Add([.. "UTP"u8, 1, 2, .. _token]);
                return;
            }

            if (random.NextDouble() < loss || Other._token.Length == 0)
                return;
            byte[] copy = [packet[0], .. Other._token, .. packet[9..]];
            Other._packets.Insert(random.Next(Other._packets.Count + 1), copy);
        }

        public bool TryReceive(out byte[] packet)
        {
            packet = _packets.FirstOrDefault() ?? [];
            if (_packets.Count == 0)
                return false;
            _packets.RemoveAt(0);
            return true;
        }

        public void Dispose()
        {
        }
    }

    [Theory]
    [InlineData(0)]
    [InlineData(0.3)]
    public void AllMessagesArriveInOrder(double loss)
    {
        var random = new Random(1);
        Wire left = new(random, loss), right = new(random, loss);
        (left.Other, right.Other) = (right, left);
        Transport a = new(left), b = new(right);
        List<byte[]> fromA = [], fromB = [], atA = [], atB = [];
        for (var step = 0; step < 6000; step++)
        {
            if (step < 1000 && random.Next(4) == 0)
            {
                var message = new byte[random.Next(20) == 0 ? random.Next(100000) : random.Next(200)];
                random.NextBytes(message);
                var isA = random.Next(2) == 0;
                (isA ? a : b).Send(message);
                (isA ? fromA : fromB).Add(message);
            }

            a.Update(step * 0.02);
            b.Update(step * 0.02);
            while (a.TryReceive(out var message))
                atA.Add(message);
            while (b.TryReceive(out var message))
                atB.Add(message);
        }

        Assert.Null(a.Error);
        Assert.Null(b.Error);
        Assert.Equal(fromA, atB);
        Assert.Equal(fromB, atA);
        a.Dispose();
        for (var step = 0; step < 100; step++)
            b.Update(200 + step * 0.02);
        Assert.NotNull(b.Error);
    }
}
