// SPDX-License-Identifier: MIT
//
// Hosts a game of CGS for 3DS players: to them it is a host that speaks CTP (protocol/README.md), and to the host of
// the game each of them is a player like any other.

using System.Net;
using System.Net.Sockets;
using System.Text;

namespace Cgs3ds.Bridge;

/// <summary>A game of CGS that the bridge can join.</summary>
public interface IGameHost
{
    /// <summary>What to call it until it has been joined.</summary>
    string Name { get; }

    /// <summary>Gets a way to the host for one more player.</summary>
    Task<ILink> Connect();
}

public sealed class Session : IDisposable
{
    public const int DefaultPort = 17777;
    private const int Version = 1, MostPlayers = 10, MaxFrame = 128 << 10;
    private const double Silence = 120, PullInterval = 0.04, ReadyTime = 12;
    private const string HandName = "Hand", NameBefore = "Nintendo 3DS";
    private const int MaxHand = 4000; // letters, as CGS has room for them
    private const double HandPatience = 1;

    private enum State { Greeting, Joining, Welcomed, Playing, Gone }

    private sealed class Guest(Socket socket, uint number)
    {
        public readonly Socket Socket = socket;
        public readonly uint Number = number;
        public readonly CardNumbers In = new(), Out = new();
        public readonly byte[] Input = new byte[MaxFrame];
        public int InputLength;
        public readonly MemoryStream Output = new();
        public State State;
        public double Heard, Asked;
        public Task<ILink>? Connecting;
        public CgsClient? Cgs;
        public CtpPlayer Player = new("", 0, 0, 0, 0);
        public List<string> Hand = []; // as CGS has it
        public double HandDue = double.MaxValue; // when it has to have as many cards as the player says
        public ulong Deck = ulong.MaxValue;

        public int Seat => (Cgs?.Player?.Seat.Now ?? 0) + 1;
    }

    private readonly IGameHost _host;
    private readonly Action<string> _log;
    private readonly HttpClient _http;
    private readonly Socket _listener;
    private readonly Socket? _finder;
    private readonly int _port;
    private readonly List<Guest> _guests = [];
    private readonly Mirror _mirror = new();
    private CtpTable _told = new();
    private Guest? _watcher;
    private Task<ILink>? _scouting; // the first look into the game
    private CgsClient? _scout;
    private string _hostName = "CGS";
    private int _playerCount = 1;
    private bool _isHostLost;
    private Task<IReadOnlyList<GameBoard>>? _boards;
    private uint _version = 1, _restarted, _connections;
    private string _players = "";
    private Guest? _restarting;
    private double _now, _pulled, _restartAsked = -100;

    public Session(IGameHost host, HttpClient http, int port, Action<string> log)
    {
        _host = host;
        _http = http;
        _log = log;
        _listener = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp) { Blocking = false };
        _listener.Bind(new IPEndPoint(IPAddress.Any, port));
        _listener.Listen(8);
        _port = ((IPEndPoint)_listener.LocalEndPoint!).Port;
        try
        {
            _finder = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp) { Blocking = false };
            _finder.Bind(new IPEndPoint(IPAddress.Any, DefaultPort));
        }
        catch (SocketException)
        {
            _finder?.Dispose();
            _finder = null;
            log("3DS players have to enter the address, as something else uses port 17777 already");
        }
    }

    public int Port => _port;

    /// <summary>Of the game, or nothing until it is known.</summary>
    public string GameId { get; private set; } = "";

    /// <summary>Why the game cannot be joined at all, or null.</summary>
    public string? Error { get; private set; }

    /// <summary>Whether no 3DS is connected.</summary>
    public bool IsIdle => _guests.Count == 0;

    /// <summary>Whether the host has gone, and nobody plays there any more.</summary>
    public bool HasEnded => _isHostLost && IsIdle;

    public string GameName => GameId == "" ? _host.Name : GameId.Split('@')[0];

    /// <summary>Does all that there is to do. Call it often.</summary>
    public void Update(double now)
    {
        _now = now;
        if (GameId == "" && Error == null)
            Scout();
        Accept();
        AnswerFinders();
        foreach (var guest in _guests)
        {
            guest.Cgs?.Update(now);
            Progress(guest);
            Receive(guest);
        }

        Watch();
        if (now - _pulled >= PullInterval)
            Pull();
        TellPlayers();
        foreach (var guest in _guests)
            Flush(guest);
        foreach (var guest in _guests.Where(guest => guest.State == State.Gone).ToList())
            Remove(guest);
    }

    // --- The first look into the game ---

    // 3DS players only join games that they have, so the bridge has to know which one it is before anybody comes.
    private void Scout()
    {
        _scouting ??= _host.Connect();
        if (_scouting.IsFaulted)
        {
            Error = Explain(_scouting.Exception);
            return;
        }

        if (!_scouting.IsCompleted)
            return;
        _scout ??= new CgsClient(_scouting.Result);
        _scout.Update(_now);
        Error = _scout.Error;
        if (_scout.IsReady)
            Learn(_scout);
        if (Error != null || GameId != "")
            _scout.Dispose();
    }

    private void Learn(CgsClient cgs)
    {
        _hostName = cgs.World.Players.FirstOrDefault(player => player.Seat.Now == 0)?.Name.Now ?? _hostName;
        _playerCount = cgs.World.Players.Count(player => player.Id != cgs.Player?.Id);
        if (GameId == cgs.GameId)
            return;
        GameId = cgs.GameId;
        _boards = GameFile.ReadBoards(_http, cgs.GameUrl);
    }

    private string Explain(AggregateException problem)
    {
        if (problem.InnerException is BridgeException known)
            return known.Message;
        _log(problem.InnerException?.ToString() ?? "");
        return "The game cannot be reached";
    }

    // --- Connections of 3DS players ---

    private void Accept()
    {
        while (_listener.Poll(0, SelectMode.SelectRead))
            try
            {
                var socket = _listener.Accept();
                socket.Blocking = false;
                socket.NoDelay = true;
                var guest = new Guest(socket, ++_connections) { Heard = _now };
                _guests.Add(guest);
                if (_guests.Count > MostPlayers || _connections >= Mirror.Connection)
                    Refuse(guest, "This game is full");
            }
            catch (SocketException)
            {
                return;
            }
    }

    private void AnswerFinders()
    {
        var buffer = new byte[64];
        EndPoint from = new IPEndPoint(IPAddress.Any, 0);
        while (_finder?.Available > 0)
            try
            {
                var length = _finder.ReceiveFrom(buffer, ref from);
                if (length < 5 || GameId == "" || !buffer.AsSpan(0, 4).SequenceEqual("CTP?"u8))
                    continue;
                var count = _watcher?.Cgs?.World.Players.Count() ?? _playerCount;
                _finder.SendTo(new ByteWriter().Bytes("CTP!"u8).U8(Version).U16(_port).U8(count)
                    .U8(MostPlayers).ShortText(GameId).ShortText(GameName).ShortText(_hostName, 31).ToArray(), from);
            }
            catch (SocketException)
            {
                // From one that has gone
            }
    }

    private static void Send(Guest guest, FrameType type, ByteWriter? content = null)
    {
        var length = content?.Length ?? 0;
        guest.Output.Write([(byte)type, (byte)length, (byte)(length >> 8), (byte)(length >> 16)]);
        if (content != null)
            guest.Output.Write(content.Span);
    }

    private static void Refuse(Guest guest, string why)
    {
        Send(guest, FrameType.Refused, new ByteWriter().ShortText(why));
        guest.State = State.Gone;
    }

    private static void Flush(Guest guest)
    {
        if (guest.Output.Length == 0)
            return;
        var bytes = guest.Output.GetBuffer().AsSpan(0, (int)guest.Output.Length);
        var sent = 0;
        try
        {
            while (sent < bytes.Length)
                sent += guest.Socket.Send(bytes[sent..]);
            guest.Output.SetLength(0);
        }
        catch (SocketException e) when (e.SocketErrorCode == SocketError.WouldBlock)
        {
            var rest = bytes[sent..].ToArray();
            guest.Output.SetLength(0);
            guest.Output.Write(rest);
        }
        catch (SocketException)
        {
            guest.State = State.Gone;
        }
    }

    private void Receive(Guest guest)
    {
        try
        {
            while (guest.State != State.Gone && guest.Socket.Poll(0, SelectMode.SelectRead))
            {
                var length = guest.Socket.Receive(guest.Input.AsSpan(guest.InputLength));
                if (length == 0)
                {
                    guest.State = State.Gone;
                    return;
                }

                guest.InputLength += length;
                guest.Heard = _now;
                var at = 0;
                while (guest.State != State.Gone && guest.InputLength - at >= 4)
                {
                    var size = guest.Input[at + 1] | guest.Input[at + 2] << 8 | guest.Input[at + 3] << 16;
                    if (size > MaxFrame - 4)
                        throw new ProtocolException("A frame is too long");
                    if (guest.InputLength - at - 4 < size)
                        break;
                    Handle(guest, (FrameType)guest.Input[at], new ByteReader(guest.Input.AsMemory(at + 4, size)));
                    at += 4 + size;
                }

                guest.Input.AsSpan(at, guest.InputLength - at).CopyTo(guest.Input);
                guest.InputLength -= at;
            }
        }
        catch (Exception e) when (e is SocketException or ProtocolException)
        {
            guest.State = State.Gone;
            if (e is ProtocolException)
                _log($"A 3DS sent something that this version does not know: {e.Message}");
        }

        if (_now - guest.Heard > Silence)
            guest.State = State.Gone;
    }

    private void Handle(Guest guest, FrameType type, ByteReader r)
    {
        switch (type)
        {
            case FrameType.Ping:
                Send(guest, FrameType.Pong);
                break;
            case FrameType.Hello when guest.State == State.Greeting:
                if (r.U8() != Version)
                {
                    Refuse(guest, "The bridge has another version than the app");
                    break;
                }

                guest.State = State.Joining;
                guest.Asked = _now;
                guest.Connecting = _host.Connect();
                break;
            case FrameType.Join when guest.State == State.Welcomed:
                Join(guest, r);
                break;
            case FrameType.Profile when guest.State == State.Playing:
                TakeProfile(guest, CtpPlayer.Read(r));
                break;
            case FrameType.Edit when guest.State == State.Playing:
                Edit(guest, r);
                break;
            case FrameType.Restart when guest.State == State.Playing:
                _restarting = guest;
                _restartAsked = _now;
                guest.Cgs!.Restart();
                break;
            default:
                throw new ProtocolException($"A message of type {(byte)type} at the wrong time");
        }
    }

    // --- Joining ---

    private void Progress(Guest guest)
    {
        if (guest.State == State.Joining && guest.Connecting is { IsCompleted: true } connecting)
        {
            guest.Connecting = null;
            if (connecting.IsFaulted)
            {
                Fail(guest, Explain(connecting.Exception));
                return;
            }

            guest.Cgs = new CgsClient(connecting.Result);
        }

        if (guest.Cgs?.Error is { } problem)
        {
            _isHostLost = true;
            Fail(guest, problem);
            return;
        }

        if (guest.State != State.Joining)
            return;
        if (guest.Cgs is not { IsReady: true })
        {
            if (_now - guest.Asked > ReadyTime)
            {
                _isHostLost = true;
                Fail(guest, "The host of the game does not answer");
            }

            return;
        }

        if (guest.Seat > MostPlayers)
        {
            Fail(guest, "This game is full");
            return;
        }

        guest.Cgs.SetName(NameBefore);
        Learn(guest.Cgs);
        Send(guest, FrameType.Welcome, new ByteWriter().U8(Version).U8(guest.Seat).U32(guest.Number << Mirror.IdShift)
            .ShortText(GameId).ShortText(GameName));
        guest.State = State.Welcomed;
    }

    private void Fail(Guest guest, string why)
    {
        if (guest.State == State.Gone)
            return;
        _log(why);
        if (guest.State is State.Greeting or State.Joining)
            Refuse(guest, why);
        else
            Send(guest, FrameType.Closed);
        guest.State = State.Gone;
    }

    private void Join(Guest guest, ByteReader r)
    {
        var player = CtpPlayer.Read(r);
        guest.State = State.Playing;
        guest.Cgs!.AddHand(HandName);
        Watch();
        Pull(guest == _watcher);
        TakeProfile(guest, player, true);
        _log($"{player.Name} plays at seat {guest.Seat}");
        SendChanges(guest, CtpTable.Compare(new CtpTable(), _mirror.Table));
    }

    private void TakeProfile(Guest guest, CtpPlayer player, bool isFirst = false)
    {
        if (isFirst || guest.Player.Name != player.Name)
            guest.Cgs!.SetName(player.Name);
        if (isFirst || guest.Player.Points != player.Points)
            guest.Cgs!.SetPoints(player.Points);
        guest.Player = player;
        // If the cards come from the table, an EDIT that says which ones is about to follow
        if (player.Held != guest.Hand.Count)
            guest.HandDue = _now + HandPatience;
    }

    private void Remove(Guest guest)
    {
        _guests.Remove(guest);
        Flush(guest);
        guest.Socket.Dispose();
        guest.Connecting?.ContinueWith(link => link.Result.Dispose(), TaskContinuationOptions.OnlyOnRanToCompletion);
        if (guest.State == State.Gone && guest.Cgs?.IsReady == true && guest.Player.Name != "")
            _log($"{guest.Player.Name} has left");
        Release(guest);
        guest.Cgs?.Dispose();
    }

    // Lets go of what the player was moving.
    private void Release(Guest guest)
    {
        if (guest.Cgs?.Player == null || guest.Player.Name == "")
            return;
        var table = _mirror.Table;
        var seat = guest.Seat;
        for (var i = 0; i < table.Stacks.Count; i++)
            if (table.Stacks[i].Holder == seat)
                table.Stacks[i] = table.Stacks[i] with { Holder = 0, Version = _version + 1 };
        for (var i = 0; i < table.Items.Count; i++)
            if (table.Items[i].Holder == seat)
                table.Items[i] = table.Items[i] with { Holder = 0, Version = _version + 1 };
        Publish(null);
    }

    // --- The table ---

    // One of the players has to be the one through whom the bridge sees the table.
    private void Watch()
    {
        if (_watcher is { State: State.Playing })
            return;
        if (_watcher?.Cgs is { } old)
        {
            old.Changed -= OnChanged;
            old.Restarted -= OnRestarted;
        }

        _watcher = _guests.Find(guest => guest.State == State.Playing);
        if (_watcher == null)
        {
            // Nobody sees the table, so there is nothing to keep
            _mirror.Clear();
            _mirror.Watch(null);
            _told = _mirror.Table.Copy();
            _players = "";
            return;
        }

        _watcher.Cgs!.Changed += OnChanged;
        _watcher.Cgs!.Restarted += OnRestarted;
        _mirror.Watch(_watcher.Cgs);
    }

    private void OnChanged(CgsObject changed) => _mirror.OnChanged(changed, _now);

    private void OnRestarted()
    {
        var by = _restarting is { State: State.Playing } && _now - _restartAsked < 10 ? _restarting.Seat : 1;
        _restarting = null;
        _mirror.Clear();
        _told = new CtpTable();
        _restarted = ++_version;
        foreach (var guest in _guests.Where(guest => guest.State == State.Playing))
        {
            guest.Player = guest.Player with { Hand = 0, Held = 0, Deck = 0 };
            guest.Deck = ulong.MaxValue;
            UpdateHand(guest, []);
            Send(guest, FrameType.Restarted, new ByteWriter().U32(_version).U8(by));
        }
    }

    private void Pull(bool isFirst = false)
    {
        _pulled = _now;
        if (_boards is { IsCompletedSuccessfully: true })
            _mirror.Boards = _boards.Result;
        if (_mirror.Pull(_version + 1, _now, isFirst))
            Publish(null);
        foreach (var guest in _guests.Where(guest => guest.State == State.Playing))
        {
            UpdateDeck(guest);
            if (_now >= guest.HandDue)
                UpdateHand(guest, []);
        }
    }

    private void SendChanges(Guest guest, List<CtpChange> changes)
    {
        var w = new ByteWriter().U32(_version);
        foreach (var change in changes)
            CtpTable.Write(w, change, guest.Out);
        Send(guest, FrameType.Changes, w);
    }

    // Tells all but the one who made the changes.
    private void Publish(Guest? except)
    {
        var changes = CtpTable.Compare(_told, _mirror.Table);
        _told = _mirror.Table.Copy();
        if (changes.Count == 0)
            return;
        _version++;
        foreach (var guest in _guests.Where(guest => guest.State == State.Playing && guest != except))
            SendChanges(guest, changes);
    }

    // Whether nobody else has changed or is moving what the player wants to change.
    private bool IsAllowed(Guest guest, CtpTable table, CtpChange change, uint seen)
    {
        if (change is BoardsChange)
            return true;
        var holder = change switch
        {
            StackChange(var stack, var parts, _) when parts.HasFlag(StackParts.Look) => stack.Holder,
            ItemChange(var item) => item.Holder,
            _ => 0
        };
        if (holder != 0 && holder != guest.Seat)
            return false;
        if (change is ItemChange(var made) && (made.Sides is < 0 or > 999 || made.Color > 4))
            return false;
        CtpStack? oldStack = table.Stack(change.Id);
        var oldItem = table.Item(change.Id);
        if (oldStack == null && oldItem == null)
            return change.Id >> Mirror.IdShift == guest.Number;
        holder = oldStack?.Holder ?? oldItem!.Holder;
        return (oldStack?.Version ?? oldItem!.Version) <= seen && (holder == 0 || holder == guest.Seat);
    }

    private void Edit(Guest guest, ByteReader r)
    {
        uint number = r.U32(), seen = r.U32();
        int held = r.U16();
        // What has happened in CGS until now counts first
        Pull();
        var table = _mirror.Table.Copy();
        var changes = new List<CtpChange>();
        var isAllowed = seen >= _restarted && held <= CtpTable.MaxCards;
        while (r.Remaining > 0)
        {
            // Reads all of them, even if they are not allowed, as they may introduce cards
            var change = CtpTable.Read(r, guest.In);
            isAllowed = isAllowed && IsAllowed(guest, table, change, seen) && table.Apply(change, _version + 1);
            changes.Add(change);
        }

        isAllowed = isAllowed && table.CardCount + held <= CtpTable.MaxCards;
        if (isAllowed)
        {
            var moved = CardsGone(_mirror.Table, table, changes);
            _mirror.Push(guest.Cgs!, table, changes);
            guest.Player = guest.Player with { Held = held };
            UpdateHand(guest, moved);
            Publish(guest);
        }

        Send(guest, FrameType.Answer, new ByteWriter().U32(number).Bool(isAllowed).U32(_version));
    }

    // --- Hands and decks ---

    // Which cards are not on the table any more, and, with a minus, how many of each have come to it.
    private static Dictionary<string, int> CardsGone(CtpTable from, CtpTable to, List<CtpChange> changes)
    {
        var gone = new Dictionary<string, int>();
        void Count(CtpStack? stack, int step)
        {
            foreach (var card in stack?.Cards ?? [])
                gone[card.Id] = gone.GetValueOrDefault(card.Id) + step;
        }

        foreach (var id in changes.Where(change => change is StackChange or StackGone).Select(change => change.Id)
                     .Distinct())
        {
            Count(from.Stack(id), 1);
            Count(to.Stack(id), -1);
        }

        return gone;
    }

    // 3DS players only say how many cards they hold. Which ones those are follows from what they take and play.
    private void UpdateHand(Guest guest, Dictionary<string, int> gone)
    {
        guest.HandDue = double.MaxValue;
        var hand = new List<string>(guest.Hand);
        foreach (var (card, count) in gone)
            for (var i = count; i < 0; i++)
                hand.Remove(card);
        foreach (var (card, count) in gone)
            for (var i = 0; i < count && hand.Count < guest.Player.Held; i++)
                hand.Add(card);
        if (hand.Count > guest.Player.Held)
            hand.RemoveRange(guest.Player.Held, hand.Count - guest.Player.Held);
        // CGS only shows the others how many there are, so any card will do for those that are not known
        var any = hand.Count > 0 ? hand[^1] : _mirror.Table.Stacks.FirstOrDefault()?.Cards[0].Id;
        while (any != null && hand.Count < guest.Player.Held)
            hand.Add(any);
        while (hand.Sum(card => card.Length + 1) > MaxHand)
            hand.RemoveAt(hand.Count - 1);
        for (var i = guest.Hand.Count - 1; i >= 0; i--)
        {
            var card = guest.Hand[i];
            if (guest.Hand.Count(other => other == card) <= hand.Count(other => other == card))
                continue;
            guest.Cgs!.EditHand(card, i, -1, guest.Hand);
            guest.Hand.RemoveAt(i);
        }

        foreach (var card in hand.Distinct().ToList())
            for (var i = guest.Hand.Count(other => other == card); i < hand.Count(other => other == card); i++)
            {
                guest.Cgs!.EditHand(card, -1, guest.Hand.Count, guest.Hand);
                guest.Hand.Add(card);
            }
    }

    private void UpdateDeck(Guest guest)
    {
        ulong deck;
        if (guest.Player.Deck == 0)
            deck = ulong.MaxValue;
        else if (_mirror.ObjectOf(guest.Player.Deck) is { } found)
            deck = found;
        else
            return; // it is on its way
        if (deck == guest.Deck)
            return;
        guest.Deck = deck;
        guest.Cgs!.SetDeck(deck);
    }

    // --- Players ---

    private void TellPlayers()
    {
        if (_watcher?.Cgs?.World is not { } world)
            return;
        var players = new SortedDictionary<int, CtpPlayer>();
        foreach (var player in world.Players)
        {
            var guest = _guests.Find(guest => guest.Cgs?.Player?.Id == player.Id && guest.State != State.Gone);
            if (player.Seat.Now is < 0 or >= MostPlayers || guest is { State: not State.Playing })
                continue;
            var counts = player.HandCounts.ToList();
            players[player.Seat.Now + 1] = guest?.Player ?? new CtpPlayer(player.Name.Now, player.Points.Now,
                counts.ElementAtOrDefault(player.CurrentHand.Now), counts.Sum(), _mirror.IdOf(player.Deck.Now));
        }

        var w = new ByteWriter().U8(players.Count);
        foreach (var (seat, player) in players)
            player.Write(w.U8(seat));
        var text = Encoding.Latin1.GetString(w.Span) + string.Join(',',
            _guests.Where(guest => guest.State == State.Playing).Select(guest => guest.Number));
        if (text == _players)
            return;
        _players = text;
        foreach (var guest in _guests.Where(guest => guest.State == State.Playing))
            Send(guest, FrameType.Players, w);
    }

    public void Dispose()
    {
        foreach (var guest in _guests.ToList())
        {
            if (guest.State != State.Gone)
                Send(guest, FrameType.Closed);
            Remove(guest);
        }

        if (GameId == "" && Error == null)
            _scout?.Dispose();
        _listener.Dispose();
        _finder?.Dispose();
    }
}
