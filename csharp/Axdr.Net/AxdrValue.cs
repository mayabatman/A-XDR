using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;

namespace Axdr
{
    /// <summary>
    /// Неизменяемое значение A-XDR (скаляр, array, structure или compact-array).
    /// Создаётся фабриками <c>Create*</c> либо <see cref="AxdrCodec.Parse(byte[])"/>.
    /// </summary>
    public sealed class AxdrValue
    {
        /// <summary>Максимум уровней в дереве; совпадает с пределом нативной библиотеки.</summary>
        public const int MaxHeight = 33;

        private static readonly UTF8Encoding StrictUtf8 = new UTF8Encoding(false, true);

        private readonly object? scalar;
        private readonly AxdrValue[] children;
        private readonly byte[]? compactDescription;
        private readonly int height;

        private AxdrValue(
            AxdrDataType type, object? scalar, AxdrValue[]? children, byte[]? compactDescription)
        {
            Type = type;
            this.scalar = scalar;
            this.children = children ?? Array.Empty<AxdrValue>();
            this.compactDescription = compactDescription;

            int tallestChild = 0;
            foreach (AxdrValue child in this.children)
            {
                tallestChild = Math.Max(tallestChild, child.height);
            }
            height = tallestChild + 1;
            if (height > MaxHeight)
            {
                throw new ArgumentException("Превышена допустимая вложенность (" + MaxHeight + " уровня)");
            }
        }

        public AxdrDataType Type { get; }

        /// <summary>Дочерние элементы (для array, structure, compact-array), иначе пусто.</summary>
        public IReadOnlyList<AxdrValue> Children => children;

        /// <summary>
        /// Описание типа элементов compact-array в формате A-XDR (если оно известно: при разборе или
        /// если задано явно). Для остальных типов — null.
        /// </summary>
        public byte[]? CompactDescription =>
            compactDescription == null ? null : (byte[])compactDescription.Clone();

        // ---------- Фабрики: скаляры ----------

        public static AxdrValue CreateNull() => new AxdrValue(AxdrDataType.NullData, null, null, null);
        public static AxdrValue CreateDontCare() => new AxdrValue(AxdrDataType.DontCare, null, null, null);
        public static AxdrValue CreateBoolean(bool value) => new AxdrValue(AxdrDataType.Boolean, value, null, null);

        public static AxdrValue CreateInteger(sbyte value) => CreateSignedValue(AxdrDataType.Integer, value);
        public static AxdrValue CreateBcd(sbyte value) => CreateSignedValue(AxdrDataType.Bcd, value);
        public static AxdrValue CreateLong(short value) => CreateSignedValue(AxdrDataType.Long, value);
        public static AxdrValue CreateDoubleLong(int value) => CreateSignedValue(AxdrDataType.DoubleLong, value);
        public static AxdrValue CreateLong64(long value) => CreateSignedValue(AxdrDataType.Long64, value);

        public static AxdrValue CreateUnsigned(byte value) => CreateUnsignedValue(AxdrDataType.Unsigned, value);
        public static AxdrValue CreateEnum(byte value) => CreateUnsignedValue(AxdrDataType.Enum, value);
        public static AxdrValue CreateLongUnsigned(ushort value) => CreateUnsignedValue(AxdrDataType.LongUnsigned, value);
        public static AxdrValue CreateDoubleLongUnsigned(uint value) => CreateUnsignedValue(AxdrDataType.DoubleLongUnsigned, value);
        public static AxdrValue CreateLong64Unsigned(ulong value) => CreateUnsignedValue(AxdrDataType.Long64Unsigned, value);

        public static AxdrValue CreateFloat32(float value) => new AxdrValue(AxdrDataType.Float32, (double)value, null, null);
        public static AxdrValue CreateFloat64(double value) => new AxdrValue(AxdrDataType.Float64, value, null, null);

        public static AxdrValue CreateOctetString(byte[] value)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }
            return new AxdrValue(AxdrDataType.OctetString, (byte[])value.Clone(), null, null);
        }

        /// <summary>
        /// visible-string: каждый символ кодируется одним байтом (ISO-8859-1, т. е. символы до U+00FF),
        /// что без потерь соответствует разбору любых байт, пришедших от устройства.
        /// </summary>
        public static AxdrValue CreateVisibleString(string value)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }
            byte[] bytes = new byte[value.Length];
            for (int index = 0; index < value.Length; index++)
            {
                if (value[index] > 0xFF)
                {
                    throw new ArgumentException("visible-string допускает только символы до U+00FF", nameof(value));
                }
                bytes[index] = (byte)value[index];
            }
            return new AxdrValue(AxdrDataType.VisibleString, bytes, null, null);
        }

        public static AxdrValue CreateUtf8String(string value)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }
            return new AxdrValue(AxdrDataType.Utf8String, StrictUtf8.GetBytes(value), null, null);
        }

        public static AxdrValue CreateBitString(byte[] bytes, int bitCount) =>
            new AxdrValue(
                AxdrDataType.BitString,
                new AxdrBitString((byte[])(bytes ?? throw new ArgumentNullException(nameof(bytes))).Clone(), bitCount),
                null,
                null);

        public static AxdrValue CreateDateTime(AxdrDateTime value) => new AxdrValue(AxdrDataType.DateTime, value, null, null);
        public static AxdrValue CreateDate(AxdrDate value) => new AxdrValue(AxdrDataType.Date, value, null, null);
        public static AxdrValue CreateTime(AxdrTime value) => new AxdrValue(AxdrDataType.Time, value, null, null);

        // ---------- Фабрики: контейнеры ----------

        public static AxdrValue CreateArray(IEnumerable<AxdrValue> elements) =>
            new AxdrValue(AxdrDataType.Array, null, ToArray(elements), null);

        public static AxdrValue CreateStructure(IEnumerable<AxdrValue> members) =>
            new AxdrValue(AxdrDataType.Structure, null, ToArray(members), null);

        /// <summary>
        /// compact-array. Описание типа элементов выводится из первого элемента; для пустого
        /// compact-array его нужно передать явно (формат A-XDR TypeDescription).
        /// </summary>
        public static AxdrValue CreateCompactArray(IEnumerable<AxdrValue> elements, byte[]? elementDescription = null) =>
            new AxdrValue(
                AxdrDataType.CompactArray,
                null,
                ToArray(elements),
                elementDescription == null ? null : (byte[])elementDescription.Clone());

        // ---------- Чтение значений ----------

        public bool AsBoolean() => (bool)Require(AxdrDataType.Boolean);

        /// <summary>Для integer, bcd, long, double-long, long64.</summary>
        public long AsInt64()
        {
            switch (Type)
            {
                case AxdrDataType.Integer:
                case AxdrDataType.Bcd:
                case AxdrDataType.Long:
                case AxdrDataType.DoubleLong:
                case AxdrDataType.Long64:
                    return (long)scalar!;
                default:
                    throw Mismatch("знаковым целым");
            }
        }

        /// <summary>Для unsigned, enum, long-unsigned, double-long-unsigned, long64-unsigned.</summary>
        public ulong AsUInt64()
        {
            switch (Type)
            {
                case AxdrDataType.Unsigned:
                case AxdrDataType.Enum:
                case AxdrDataType.LongUnsigned:
                case AxdrDataType.DoubleLongUnsigned:
                case AxdrDataType.Long64Unsigned:
                    return (ulong)scalar!;
                default:
                    throw Mismatch("беззнаковым целым");
            }
        }

        /// <summary>Для float32 и float64.</summary>
        public double AsDouble()
        {
            if (Type != AxdrDataType.Float32 && Type != AxdrDataType.Float64)
            {
                throw Mismatch("числом с плавающей точкой");
            }
            return (double)scalar!;
        }

        /// <summary>Копия содержимого octet-string, visible-string или utf8-string.</summary>
        public byte[] AsBytes()
        {
            if (Type != AxdrDataType.OctetString && Type != AxdrDataType.VisibleString &&
                Type != AxdrDataType.Utf8String)
            {
                throw Mismatch("строкой байт");
            }
            return (byte[])((byte[])scalar!).Clone();
        }

        /// <summary>
        /// Текст visible-string (ISO-8859-1) или utf8-string. Недопустимые последовательности UTF-8
        /// заменяются на U+FFFD; точные байты доступны через <see cref="AsBytes"/>.
        /// </summary>
        public string AsString()
        {
            byte[] bytes;
            switch (Type)
            {
                case AxdrDataType.VisibleString:
                    bytes = (byte[])scalar!;
                    char[] chars = new char[bytes.Length];
                    for (int index = 0; index < bytes.Length; index++)
                    {
                        chars[index] = (char)bytes[index];
                    }
                    return new string(chars);
                case AxdrDataType.Utf8String:
                    return Encoding.UTF8.GetString((byte[])scalar!);
                default:
                    throw Mismatch("текстовой строкой");
            }
        }

        public AxdrBitString AsBitString() => (AxdrBitString)Require(AxdrDataType.BitString);
        public AxdrDateTime AsDateTime() => (AxdrDateTime)Require(AxdrDataType.DateTime);
        public AxdrDate AsDate() => (AxdrDate)Require(AxdrDataType.Date);
        public AxdrTime AsTime() => (AxdrTime)Require(AxdrDataType.Time);

        // ---------- Текстовое представление ----------

        public override string ToString()
        {
            StringBuilder builder = new StringBuilder();
            Format(builder, 0);
            return builder.ToString();
        }

        private void Format(StringBuilder builder, int indent)
        {
            builder.Append(' ', indent * 2).Append(TypeName(Type));
            switch (Type)
            {
                case AxdrDataType.Array:
                case AxdrDataType.Structure:
                case AxdrDataType.CompactArray:
                    builder.Append(" [").Append(children.Length).Append("]\n");
                    foreach (AxdrValue child in children)
                    {
                        child.Format(builder, indent + 1);
                    }
                    return;
                case AxdrDataType.NullData:
                case AxdrDataType.DontCare:
                    builder.Append('\n');
                    return;
            }
            builder.Append(": ").Append(FormatScalar()).Append('\n');
        }

        private string FormatScalar()
        {
            switch (scalar)
            {
                case byte[] bytes when Type == AxdrDataType.OctetString:
                    return "0x" + AxdrCodec.ToHex(bytes);
                case byte[] _ when Type == AxdrDataType.VisibleString || Type == AxdrDataType.Utf8String:
                    return "\"" + AsString() + "\"";
                case AxdrBitString bits:
                    return bits.BitCount + " bit, 0x" + AxdrCodec.ToHex(bits.Bytes);
                case AxdrDateTime stamp:
                    return string.Format(
                        CultureInfo.InvariantCulture,
                        "{0}-{1}-{2} {3}:{4}:{5}.{6} dev={7} status={8}",
                        stamp.Year, stamp.Month, stamp.DayOfMonth, stamp.Hour, stamp.Minute, stamp.Second,
                        stamp.Hundredths, stamp.Deviation, stamp.ClockStatus);
                case AxdrDate date:
                    return string.Format(
                        CultureInfo.InvariantCulture, "{0}-{1}-{2} dow={3}",
                        date.Year, date.Month, date.DayOfMonth, date.DayOfWeek);
                case AxdrTime time:
                    return string.Format(
                        CultureInfo.InvariantCulture, "{0}:{1}:{2}.{3}",
                        time.Hour, time.Minute, time.Second, time.Hundredths);
                case bool flag:
                    return flag ? "true" : "false";
                case IFormattable formattable:
                    return formattable.ToString(null, CultureInfo.InvariantCulture);
                default:
                    return scalar?.ToString() ?? string.Empty;
            }
        }

        private static string TypeName(AxdrDataType type)
        {
            switch (type)
            {
                case AxdrDataType.NullData: return "null-data";
                case AxdrDataType.DoubleLong: return "double-long";
                case AxdrDataType.DoubleLongUnsigned: return "double-long-unsigned";
                case AxdrDataType.OctetString: return "octet-string";
                case AxdrDataType.VisibleString: return "visible-string";
                case AxdrDataType.Utf8String: return "utf8-string";
                case AxdrDataType.LongUnsigned: return "long-unsigned";
                case AxdrDataType.CompactArray: return "compact-array";
                case AxdrDataType.Long64: return "long64";
                case AxdrDataType.Long64Unsigned: return "long64-unsigned";
                case AxdrDataType.DateTime: return "date-time";
                case AxdrDataType.DontCare: return "dont-care";
                case AxdrDataType.BitString: return "bit-string";
                default: return type.ToString().ToLowerInvariant();
            }
        }

        // ---------- Внутренние помощники ----------

        private static AxdrValue CreateSignedValue(AxdrDataType type, long value) =>
            new AxdrValue(type, value, null, null);

        private static AxdrValue CreateUnsignedValue(AxdrDataType type, ulong value) =>
            new AxdrValue(type, value, null, null);

        private static AxdrValue[] ToArray(IEnumerable<AxdrValue> elements)
        {
            if (elements == null)
            {
                throw new ArgumentNullException(nameof(elements));
            }
            List<AxdrValue> result = new List<AxdrValue>(elements);
            foreach (AxdrValue element in result)
            {
                if (element == null)
                {
                    throw new ArgumentException("Коллекция содержит null", nameof(elements));
                }
            }
            return result.ToArray();
        }

        private object Require(AxdrDataType expected)
        {
            if (Type != expected)
            {
                throw Mismatch(TypeName(expected));
            }
            return scalar!;
        }

        private InvalidOperationException Mismatch(string wanted) =>
            new InvalidOperationException(
                "Значение типа " + TypeName(Type) + " нельзя прочитать как " + wanted);

        // ---------- Преобразование из нативного дерева и в него ----------

        internal static AxdrValue FromNative(IntPtr native)
        {
            NativeMethods.Check(NativeMethods.axdr_value_get_type(native, out int rawType));
            AxdrDataType type = (AxdrDataType)rawType;
            switch (type)
            {
                case AxdrDataType.Array:
                case AxdrDataType.Structure:
                case AxdrDataType.CompactArray:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_child_count(native, out uint count));
                    AxdrValue[] items = new AxdrValue[count];
                    for (uint index = 0; index < count; index++)
                    {
                        NativeMethods.Check(NativeMethods.axdr_value_get_child(native, index, out IntPtr child));
                        items[index] = FromNative(child);
                    }
                    byte[]? description = type == AxdrDataType.CompactArray ? ReadCompactDescription(native) : null;
                    return new AxdrValue(type, null, items, description);
                }
                case AxdrDataType.NullData:
                case AxdrDataType.DontCare:
                    return new AxdrValue(type, null, null, null);
                case AxdrDataType.Boolean:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_bool(native, out int flag));
                    return new AxdrValue(type, flag != 0, null, null);
                }
                case AxdrDataType.Integer:
                case AxdrDataType.Bcd:
                case AxdrDataType.Long:
                case AxdrDataType.DoubleLong:
                case AxdrDataType.Long64:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_int64(native, out long number));
                    return new AxdrValue(type, number, null, null);
                }
                case AxdrDataType.Unsigned:
                case AxdrDataType.Enum:
                case AxdrDataType.LongUnsigned:
                case AxdrDataType.DoubleLongUnsigned:
                case AxdrDataType.Long64Unsigned:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_uint64(native, out ulong number));
                    return new AxdrValue(type, number, null, null);
                }
                case AxdrDataType.Float32:
                case AxdrDataType.Float64:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_double(native, out double number));
                    return new AxdrValue(type, number, null, null);
                }
                case AxdrDataType.OctetString:
                case AxdrDataType.VisibleString:
                case AxdrDataType.Utf8String:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_bytes(native, out IntPtr data, out uint size));
                    return new AxdrValue(type, NativeMethods.CopyBytes(data, size), null, null);
                }
                case AxdrDataType.BitString:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_bit_string(
                        native, out IntPtr data, out uint byteCount, out uint bitCount));
                    if (bitCount > int.MaxValue)
                    {
                        throw new AxdrException(AxdrErrorCode.LimitExceeded, "bit-string длиннее 2^31 бит");
                    }
                    AxdrBitString bits = new AxdrBitString(NativeMethods.CopyBytes(data, byteCount), (int)bitCount);
                    return new AxdrValue(type, bits, null, null);
                }
                case AxdrDataType.DateTime:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_date_time(native, out AxdrDateTime stamp));
                    return new AxdrValue(type, stamp, null, null);
                }
                case AxdrDataType.Date:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_date(native, out AxdrDate date));
                    return new AxdrValue(type, date, null, null);
                }
                case AxdrDataType.Time:
                {
                    NativeMethods.Check(NativeMethods.axdr_value_get_time(native, out AxdrTime time));
                    return new AxdrValue(type, time, null, null);
                }
                default:
                    throw new AxdrException(
                        AxdrErrorCode.Internal, "Неожиданный тип значения: " + rawType.ToString(CultureInfo.InvariantCulture));
            }
        }

        private static byte[]? ReadCompactDescription(IntPtr native)
        {
            NativeMethods.Check(NativeMethods.axdr_value_get_compact_description(native, out BufferHandle buffer));
            using (buffer)
            {
                if (buffer.IsInvalid)
                {
                    return null;
                }
                return NativeMethods.CopyBytes(
                    NativeMethods.axdr_buffer_data(buffer), NativeMethods.axdr_buffer_size(buffer));
            }
        }

        internal ValueHandle ToNative()
        {
            NativeMethods.Check(NativeMethods.axdr_value_create((int)Type, out ValueHandle handle));
            try
            {
                Populate(handle);
                return handle;
            }
            catch
            {
                handle.Dispose();
                throw;
            }
        }

        private void Populate(ValueHandle handle)
        {
            switch (Type)
            {
                case AxdrDataType.Array:
                case AxdrDataType.Structure:
                case AxdrDataType.CompactArray:
                    if (compactDescription != null)
                    {
                        NativeMethods.Check(NativeMethods.axdr_value_set_compact_description(
                            handle, compactDescription, (uint)compactDescription.Length));
                    }
                    foreach (AxdrValue child in children)
                    {
                        ValueHandle childHandle = child.ToNative();
                        int code = NativeMethods.axdr_value_add_child(handle, childHandle);
                        // Нативная сторона забирает владение дочерним значением при любом исходе.
                        childHandle.SetHandleAsInvalid();
                        NativeMethods.Check(code);
                    }
                    return;
                case AxdrDataType.NullData:
                case AxdrDataType.DontCare:
                    return;
                case AxdrDataType.Boolean:
                    NativeMethods.Check(NativeMethods.axdr_value_set_bool(handle, (bool)scalar! ? 1 : 0));
                    return;
                case AxdrDataType.Integer:
                case AxdrDataType.Bcd:
                case AxdrDataType.Long:
                case AxdrDataType.DoubleLong:
                case AxdrDataType.Long64:
                    NativeMethods.Check(NativeMethods.axdr_value_set_int64(handle, (long)scalar!));
                    return;
                case AxdrDataType.Unsigned:
                case AxdrDataType.Enum:
                case AxdrDataType.LongUnsigned:
                case AxdrDataType.DoubleLongUnsigned:
                case AxdrDataType.Long64Unsigned:
                    NativeMethods.Check(NativeMethods.axdr_value_set_uint64(handle, (ulong)scalar!));
                    return;
                case AxdrDataType.Float32:
                case AxdrDataType.Float64:
                    NativeMethods.Check(NativeMethods.axdr_value_set_double(handle, (double)scalar!));
                    return;
                case AxdrDataType.OctetString:
                case AxdrDataType.VisibleString:
                case AxdrDataType.Utf8String:
                {
                    byte[] bytes = (byte[])scalar!;
                    NativeMethods.Check(NativeMethods.axdr_value_set_bytes(handle, bytes, (uint)bytes.Length));
                    return;
                }
                case AxdrDataType.BitString:
                {
                    AxdrBitString bits = (AxdrBitString)scalar!;
                    NativeMethods.Check(NativeMethods.axdr_value_set_bit_string(
                        handle, bits.Bytes, (uint)bits.Bytes.Length, (uint)bits.BitCount));
                    return;
                }
                case AxdrDataType.DateTime:
                {
                    AxdrDateTime stamp = (AxdrDateTime)scalar!;
                    NativeMethods.Check(NativeMethods.axdr_value_set_date_time(handle, ref stamp));
                    return;
                }
                case AxdrDataType.Date:
                {
                    AxdrDate date = (AxdrDate)scalar!;
                    NativeMethods.Check(NativeMethods.axdr_value_set_date(handle, ref date));
                    return;
                }
                case AxdrDataType.Time:
                {
                    AxdrTime time = (AxdrTime)scalar!;
                    NativeMethods.Check(NativeMethods.axdr_value_set_time(handle, ref time));
                    return;
                }
                default:
                    throw new AxdrException(AxdrErrorCode.Internal, "Неожиданный тип значения");
            }
        }
    }
}
