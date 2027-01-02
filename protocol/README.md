# CGS Table Protocol (CTP), version 2

How the players of a multiplayer game share a card table. The 3DS app (`app/source/ctp.c`, `link.c`, `server.c` and
`client.c`, all standard C with BSD sockets) is the reference; `app/tests/online_test.c` tests it on a PC. Nothing in the
protocol is specific to a console, so that CGS and others can speak it later. `tools/bridge` is a second host, in C#: it stands
between 3DS players and a game of CGS.

One player hosts. The host's table is the one that counts, and holds all that is on it, but not the hands. Players change
their own copy at once and tell the host, who accepts the change or rejects it if somebody else was faster.

## Connection

TCP, port 17777 unless the host says otherwise. All numbers are little-endian. Both sides send frames:

| Bytes | |
|---|---|
| 1 | Type |
| 3 | Length of the rest, at most 131068 |
| ... | Content |

In the content, `u8`, `u16` and `u32` are unsigned, `i16` and `i32` signed, and `f32` is an IEEE 754 float. `str` is a `u8` with
the length in bytes, followed by UTF-8. Anything that ends too early or is out of range closes the connection.

A side that has not sent anything for 5 seconds sends `PING` (the player), which the host answers with `PONG`. A side that
is silent for 120 seconds is gone. This is that long because the keyboard of a 3DS stops the app.

### From players

| Type | Name | Content |
|---|---|---|
| 1 | HELLO | `u8` version of the protocol |
| 2 | JOIN | *player* |
| 3 | PROFILE | *player*, whenever it has changed |
| 4 | EDIT | `u32` number, `u32` version seen, `u16` cards in all hands, *changes* |
| 5 | RESTART | |
| 6 | PING | |

### From the host

| Type | Name | Content |
|---|---|---|
| 65 | WELCOME | `u8` version of the protocol, `u8` seat, `u32` first id, `str` id and `str` name of the game |
| 66 | REFUSED | `str` why; then the connection is closed |
| 67 | CHANGES | `u32` version, *changes* by others |
| 68 | ANSWER | `u32` number of the EDIT, `u8` whether it is accepted, `u32` version |
| 69 | PLAYERS | `u8` count, then for each: `u8` seat, *player*. All of them, whenever anything about one has changed |
| 70 | RESTARTED | `u32` version, `u8` seat of who did it |
| 71 | PONG | |
| 72 | CLOSED | The host ends the game |

A *player* is `str` name, `i32` points, `u16` cards in the current hand, `u16` cards in all hands, and `u32` the id of the deck the
player draws from, or 0.

### Joining

1. The player sends HELLO, and the host answers with WELCOME, or REFUSED if the game is full (10 players) or the version is
   another one. Seats count from 1, which is the host. New players get the lowest free one.
2. The player opens the game with that id, and sends JOIN.
3. The host sends PLAYERS to everybody, and CHANGES with the whole table, as if it had been empty, to the new player.

## The table

- Positions are in inches from the middle of the play mat to the **center** of a thing; x grows to the right and y
  **downwards**. Rotations are clockwise degrees, at most 360 either way. Unity has y growing upwards and rotations counterclockwise.
- A single card is a stack of one. A stack without cards does not exist. Stacks lie in an order, from the bottommost up.
- Stacks, dice and counters have ids that are never used again. Players make them up, from the first id of WELCOME on; its
  upper 12 bits are different for each connection, and the lower 20 count.
- `holder` is the seat of the player who is moving something at the moment, or 0. Nobody else can change it meanwhile.
- The 3DS app does not turn dice and counters along with the view, so that they stay readable.
- `shuffles` and `rolls` count how often that was done, so that others can show it. They wrap around.

### Changes

Any number of these, until the frame ends:

| Kind | Content |
|---|---|
| 1 stack | `u32` id, `u8` parts, and then these parts, in this order |
| 2 stack gone | `u32` id |
| 3 die or counter | `u32` id, `f32` x, `f32` y, `f32` rotation, `i16` sides (0 is a counter), `i16` value, `u8` color, `u8` rolls, `u8` holder |
| 4 die or counter gone | `u32` id |
| 5 boards | `u32` bits of the game's boards (`gameBoardCards`) to put on the table, besides those there |

The kind is a `u8`. A color is white, red, green, blue or gray, from 0. The parts of a stack, as bits:

| Bit | Part |
|---|---|
| 1 place | `f32` x, `f32` y, `f32` rotation (at most 360 either way) |
| 2 look | `i8` number of the zone (`gamePlayZones`) it lies in or -1, `u8` holder, `u8` shuffles, `str` name |
| 4 cards | `u16` count, then the cards from the top |
| 8 order | `u32` id of the stack just underneath, or 0 for the bottom |

A stack that is new has all of them. In a zone, there are only single cards. Where they lie follows from their order, so
their place may be different for each player.

A card is a `u16`. Bit 15 is set if it is face up, which is the same for all cards of a stack; if not, the first one counts. The rest is its number: each direction of a connection numbers cards from 0
as they first appear. For one that has not appeared yet, the rest is 0x7FFF and the card's id in the game follows as `str`.

Face-down cards are sent like all others, so a changed client could look at them. This is the same in CGS. Only
cards in hands stay secret.

### Who is first

The host counts versions of the table: each accepted EDIT, each restart. It notes for each stack, die and counter in which version it
last changed. An EDIT says what version the player had seen. It is accepted as a whole if, for all that it changes,

- that version is not newer than the one seen, and
- nobody else is the holder;

and rejected otherwise, or if there would be more than 1000 cards or 64 dice and counters. Afterwards, the host sends CHANGES
to everybody else, and ANSWER. Players send no EDIT before the last one was answered. If it was rejected, they go back to
the host's table, including cards that went to or came from their hand.

An EDIT and CHANGES can cross. A player who gets changes to something of an EDIT that was not answered yet applies them only to
what the host's table is known to be, as the EDIT is going to be rejected.

Any player can restart. This clears the table, and also all hands. An EDIT from before that is rejected.

A player who leaves takes the cards of the hand along. What they were moving is let go.

## Finding games

By UDP on port 17777. A player who looks for games broadcasts `CTP?` and a `u8` with the version. Hosts answer the sender with
`CTP!`, `u8` version, `u16` TCP port, `u8` players, `u8` most players, `str` id and `str` name of the game, and `str` name of the host.

## Versions

- 2: Dice and counters have a rotation.
- 1: The first one. Both sides need the same version.

## Example

The first player puts the card `10_of_clubs` on the empty table, face up, 1 inch to the right and 2 above the middle, as a
stack named Pile. This is the change in the EDIT:

```
01                       a stack
01 00 10 00              id: the first connection's first
0f                       with all parts
00 00 80 3f              x = 1
00 00 00 c0              y = -2
00 00 00 00              rotation = 0
ff 00 00 04 50 69 6c 65  no zone, no holder, never shuffled, "Pile"
01 00                    one card
ff ff                    face up, and new:
0b 31 30 5f 6f 66 5f 63 6c 75 62 73   "10_of_clubs"
00 00 00 00              at the bottom
```
