// SPDX-License-Identifier: MIT

using System.Buffers.Binary;
using System.Numerics;
using System.Text;

namespace Cgs3ds.Bridge;

/// <summary>What was received ends too early, or makes no sense.</summary>
public sealed class ProtocolException(string message) : Exception(message);

/// <summary>Writes little-endian values, and the packed numbers of Netcode for GameObjects.</summary>
public sealed class ByteWriter
{
    private byte[] _data = new byte[256];

    public int Length { get; private set; }
    public ReadOnlySpan<byte> Span => _data.AsSpan(0, Length);

    public byte[] ToArray() => Span.ToArray();

    private Span<byte> Take(int count)
    {
        if (Length + count > _data.Length)
            Array.Resize(ref _data, Math.Max(_data.Length * 2, Length + count));
        Length += count;
        return _data.AsSpan(Length - count, count);
    }

    public ByteWriter U8(int value)
    {
        Take(1)[0] = (byte)value;
        return this;
    }

    public ByteWriter Bool(bool value) => U8(value ? 1 : 0);

    public ByteWriter U16(int value)
    {
        BinaryPrimitives.WriteUInt16LittleEndian(Take(2), (ushort)value);
        return this;
    }

    public ByteWriter I32(int value) => U32((uint)value);

    public ByteWriter U32(uint value)
    {
        BinaryPrimitives.WriteUInt32LittleEndian(Take(4), value);
        return this;
    }

    public ByteWriter U64(ulong value)
    {
        BinaryPrimitives.WriteUInt64LittleEndian(Take(8), value);
        return this;
    }

    public ByteWriter F32(float value)
    {
        BinaryPrimitives.WriteSingleLittleEndian(Take(4), value);
        return this;
    }

    public ByteWriter Bytes(ReadOnlySpan<byte> bytes)
    {
        bytes.CopyTo(Take(bytes.Length));
        return this;
    }

    public ByteWriter Zeros(int count)
    {
        Take(count).Clear();
        return this;
    }

    /// <summary>The lowest bits of a packed number say how many bytes it has.</summary>
    private ByteWriter Packed(ulong value, int lengthBits, int rawLength)
    {
        var limit = 1UL << (8 * rawLength - lengthBits);
        if (value >= limit)
        {
            U8(rawLength + 1);
            for (var i = 0; i < rawLength; i++)
                U8((byte)(value >> (8 * i)));
            return this;
        }

        var shifted = value << lengthBits;
        var count = Math.Max(1, (71 - BitOperations.LeadingZeroCount(shifted)) / 8);
        shifted |= (uint)count;
        // Setting the length cannot need another byte, as its bits were free
        for (var i = 0; i < count; i++)
            U8((byte)(shifted >> (8 * i)));
        return this;
    }

    public ByteWriter Packed16(int value) => Packed((ushort)value, 2, 2);
    public ByteWriter Packed32(uint value) => Packed(value, 3, 4);
    public ByteWriter Packed64(ulong value) => Packed(value, 4, 8);
    public ByteWriter PackedInt(int value) => Packed32((uint)((value << 1) ^ (value >> 31)));

    public ByteWriter Vector(Vector2 value) => F32(value.X).F32(value.Y);
    public ByteWriter Vector(Vector3 value) => F32(value.X).F32(value.Y).F32(value.Z);

    /// <summary>A rotation around the z axis, in counterclockwise degrees, as a quaternion.</summary>
    public ByteWriter Rotation(float degrees)
    {
        var half = degrees * MathF.PI / 360;
        return F32(0).F32(0).F32(MathF.Sin(half)).F32(MathF.Cos(half));
    }

    /// <summary>A string as a parameter of a remote call.</summary>
    public ByteWriter Text(string value) => Bool(true).PlainText(value);

    /// <summary>A string in a structure.</summary>
    public ByteWriter PlainText(string value)
    {
        I32(value.Length);
        Encoding.Unicode.GetBytes(value, Take(value.Length * 2));
        return this;
    }

    /// <summary>A string in a fixed number of bytes, which cuts it off if it is too long.</summary>
    public ByteWriter FixedText(string value, int size = 64)
    {
        var bytes = Encoding.UTF8.GetBytes(value);
        var length = Math.Min(bytes.Length, size - 3);
        while (length < bytes.Length && length > 0 && (bytes[length] & 0xC0) == 0x80)
            length--;
        return U16(length).Bytes(bytes.AsSpan(0, length)).Zeros(size - 2 - length);
    }

    /// <summary>A string as CTP has it: a byte with the length, then UTF-8.</summary>
    public ByteWriter ShortText(string value, int limit = 255)
    {
        var bytes = Encoding.UTF8.GetBytes(value);
        var length = Math.Min(bytes.Length, limit);
        while (length < bytes.Length && length > 0 && (bytes[length] & 0xC0) == 0x80)
            length--;
        return U8(length).Bytes(bytes.AsSpan(0, length));
    }
}

/// <summary>Reads what <see cref="ByteWriter"/> writes. Throws a <see cref="ProtocolException"/> at the end.</summary>
public sealed class ByteReader(ReadOnlyMemory<byte> data)
{
    public int Position { get; set; }
    public int Remaining => data.Length - Position;

    private ReadOnlySpan<byte> Take(int count)
    {
        if (count < 0 || count > Remaining)
            throw new ProtocolException("A message ends too early");
        Position += count;
        return data.Span.Slice(Position - count, count);
    }

    public byte U8() => Take(1)[0];
    public bool Bool() => U8() != 0;
    public ushort U16() => BinaryPrimitives.ReadUInt16LittleEndian(Take(2));
    public short I16() => (short)U16();
    public uint U32() => BinaryPrimitives.ReadUInt32LittleEndian(Take(4));
    public int I32() => (int)U32();
    public ulong U64() => BinaryPrimitives.ReadUInt64LittleEndian(Take(8));
    public float F32() => BinaryPrimitives.ReadSingleLittleEndian(Take(4));
    public byte[] Bytes(int count) => Take(count).ToArray();
    public void Skip(int count) => Take(count);

    public ByteReader Part(int count)
    {
        Take(count);
        return new ByteReader(data.Slice(Position - count, count));
    }

    private ulong Packed(int lengthBits, int rawLength)
    {
        var first = U8();
        var count = first & ((1 << lengthBits) - 1);
        ulong value = 0;
        if (count > rawLength)
        {
            for (var i = 0; i < rawLength; i++)
                value |= (ulong)U8() << (8 * i);
            return value;
        }

        value = first;
        for (var i = 1; i < count; i++)
            value |= (ulong)U8() << (8 * i);
        return value >> lengthBits;
    }

    public ushort Packed16() => (ushort)Packed(2, 2);
    public uint Packed32() => (uint)Packed(3, 4);
    public ulong Packed64() => Packed(4, 8);

    public int PackedInt()
    {
        var value = Packed32();
        return (int)(value >> 1) ^ -(int)(value & 1);
    }

    public Vector2 Vector2() => new(F32(), F32());
    public Vector3 Vector3() => new(F32(), F32(), F32());

    /// <summary>The counterclockwise degrees around the z axis of a quaternion.</summary>
    public float Rotation()
    {
        float x = F32(), y = F32(), z = F32(), w = F32();
        return MathF.Atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z)) * 180 / MathF.PI;
    }

    /// <summary>A string as a parameter of a remote call.</summary>
    public string Text() => Bool() ? PlainText() : "";

    /// <summary>A string in a structure.</summary>
    public string PlainText()
    {
        var length = I32();
        return length < 0 || length > Remaining / 2
            ? throw new ProtocolException("A text is too long")
            : Encoding.Unicode.GetString(Take(length * 2));
    }

    public string FixedText(int size = 64)
    {
        var bytes = Take(size);
        var length = Math.Min(BinaryPrimitives.ReadUInt16LittleEndian(bytes), size - 2);
        return Encoding.UTF8.GetString(bytes.Slice(2, length));
    }

    public string ShortText() => Encoding.UTF8.GetString(Take(U8()));
}
