using System.Runtime.InteropServices;

namespace Axdr
{
    /// <summary>Теги типов Data (совпадают с тегами в потоке A-XDR).</summary>
    public enum AxdrDataType : byte
    {
        NullData = 0,
        Array = 1,
        Structure = 2,
        Boolean = 3,
        BitString = 4,
        DoubleLong = 5,
        DoubleLongUnsigned = 6,
        OctetString = 9,
        VisibleString = 10,
        Utf8String = 12,
        Bcd = 13,
        Integer = 15,
        Long = 16,
        Unsigned = 17,
        LongUnsigned = 18,
        CompactArray = 19,
        Long64 = 20,
        Long64Unsigned = 21,
        Enum = 22,
        Float32 = 23,
        Float64 = 24,
        DateTime = 25,
        Date = 26,
        Time = 27,
        DontCare = 255,
    }

    /// <summary>Коды ошибок нативной библиотеки.</summary>
    public enum AxdrErrorCode
    {
        Ok = 0,
        Parse = 1,
        Encode = 2,
        OutOfMemory = 3,
        InvalidArgument = 4,
        TypeMismatch = 5,
        IndexOutOfRange = 6,
        ValueOutOfRange = 7,
        LimitExceeded = 8,
        Internal = 9,
    }

    /// <summary>
    /// COSEM date-time (12 байт). Поля передаются как есть, без пересчёта в <see cref="System.DateTime"/>:
    /// «не задано» кодируется специальными значениями (год 0xFFFF, месяц/день/час 0xFF,
    /// deviation 0x8000), а знак deviation в COSEM противоположен привычному смещению от UTC.
    /// </summary>
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct AxdrDateTime
    {
        public ushort Year;
        public byte Month;
        public byte DayOfMonth;
        public byte DayOfWeek;
        public byte Hour;
        public byte Minute;
        public byte Second;
        public byte Hundredths;
        public short Deviation;
        public byte ClockStatus;
    }

    /// <summary>COSEM date (5 байт).</summary>
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct AxdrDate
    {
        public ushort Year;
        public byte Month;
        public byte DayOfMonth;
        public byte DayOfWeek;
    }

    /// <summary>COSEM time (4 байта).</summary>
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct AxdrTime
    {
        public byte Hour;
        public byte Minute;
        public byte Second;
        public byte Hundredths;
    }

    /// <summary>Битовая строка: <see cref="BitCount"/> значащих бит в <see cref="Bytes"/>.</summary>
    public readonly struct AxdrBitString
    {
        public AxdrBitString(byte[] bytes, int bitCount)
        {
            if (bytes == null)
            {
                throw new System.ArgumentNullException(nameof(bytes));
            }
            if (bitCount < 0 || bytes.Length != (bitCount + 7) / 8)
            {
                throw new System.ArgumentException("Размер массива не соответствует числу бит", nameof(bitCount));
            }
            Bytes = bytes;
            BitCount = bitCount;
        }

        public byte[] Bytes { get; }
        public int BitCount { get; }
    }
}
