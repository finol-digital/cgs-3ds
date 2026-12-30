// SPDX-License-Identifier: MIT
namespace Cgs3ds.Converter;

/// <summary>LZ11 compression as read by libctru's decompress().</summary>
public static class Lz11
{
    private const int Window = 0x1000;
    private const int MinMatch = 3;
    private const int MaxMatch = 0x10110;
    private const int MaxChain = 64;

    public static byte[] Compress(ReadOnlySpan<byte> data)
    {
        if (data.Length >= 1 << 24)
            throw new ArgumentException("LZ11 input must be under 16 MB", nameof(data));

        var output = new List<byte>(data.Length / 2 + 16)
            { 0x11, (byte)data.Length, (byte)(data.Length >> 8), (byte)(data.Length >> 16) };
        var head = new int[1 << 16];
        Array.Fill(head, -1);
        var previous = new int[data.Length];

        var position = 0;
        while (position < data.Length)
        {
            var flagIndex = output.Count;
            output.Add(0);
            for (var bit = 7; bit >= 0 && position < data.Length; bit--)
            {
                var (length, distance) = FindMatch(data, position, head, previous);
                if (length < MinMatch)
                {
                    output.Add(data[position]);
                    length = 1;
                }
                else
                {
                    output[flagIndex] |= (byte)(1 << bit);
                    WriteMatch(output, length, distance - 1);
                }

                for (var end = position + length; position < end; position++)
                {
                    if (position + MinMatch > data.Length)
                        continue;
                    var hash = Hash(data, position);
                    previous[position] = head[hash];
                    head[hash] = position;
                }
            }
        }

        while (output.Count % 4 != 0)
            output.Add(0);
        return output.ToArray();
    }

    private static int Hash(ReadOnlySpan<byte> data, int i) =>
        ((data[i] << 8) ^ (data[i + 1] << 4) ^ data[i + 2] * 0x9E5) & 0xFFFF;

    private static (int Length, int Distance) FindMatch(ReadOnlySpan<byte> data, int position, int[] head,
        int[] previous)
    {
        var limit = Math.Min(MaxMatch, data.Length - position);
        if (limit < MinMatch)
            return (0, 0);

        var best = (Length: 0, Distance: 0);
        var candidate = head[Hash(data, position)];
        for (var i = 0; i < MaxChain && candidate >= 0 && position - candidate <= Window; i++)
        {
            var length = data.Slice(position, limit).CommonPrefixLength(data.Slice(candidate, limit));
            if (length > best.Length)
                best = (length, position - candidate);
            if (length == limit)
                break;
            candidate = previous[candidate];
        }

        return best;
    }

    private static void WriteMatch(List<byte> output, int length, int distance)
    {
        switch (length)
        {
            case <= 0x10:
                output.Add((byte)(((length - 1) << 4) | (distance >> 8)));
                break;
            case <= 0x110:
                length -= 0x11;
                output.Add((byte)(length >> 4));
                output.Add((byte)((length << 4) | (distance >> 8)));
                break;
            default:
                length -= 0x111;
                output.Add((byte)(0x10 | (length >> 12)));
                output.Add((byte)(length >> 4));
                output.Add((byte)((length << 4) | (distance >> 8)));
                break;
        }

        output.Add((byte)distance);
    }
}
