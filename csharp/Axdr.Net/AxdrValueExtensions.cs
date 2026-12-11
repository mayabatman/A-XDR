using System;
using System.Text;

namespace Axdr
{
    /// <summary>
    /// Универсальный доступ к байтовым строкам: работает одинаково для octet-string,
    /// visible-string и utf8-string, поэтому вызывающему коду не нужно знать точный тип.
    /// </summary>
    public static class AxdrValueExtensions
    {
        // Строгая ASCII-кодировка: байты выше 0x7F приводят к исключению вместо тихой подстановки '?'.
        private static readonly Encoding StrictAscii = Encoding.GetEncoding(
            "us-ascii", EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);

        /// <summary>true для octet-string, visible-string и utf8-string.</summary>
        public static bool IsByteString(this AxdrValue value)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }
            return value.Type == AxdrDataType.OctetString ||
                   value.Type == AxdrDataType.VisibleString ||
                   value.Type == AxdrDataType.Utf8String;
        }

        /// <summary>Возвращает копию байт, если значение — байтовая строка любого из трёх типов.</summary>
        public static bool TryGetBytes(this AxdrValue value, out byte[] bytes)
        {
            if (!value.IsByteString())
            {
                bytes = Array.Empty<byte>();
                return false;
            }
            bytes = value.AsBytes();
            return true;
        }

        /// <summary>
        /// Строка из ASCII-байт. Возвращает false, если значение не байтовая строка
        /// либо содержит байт выше 0x7F (в этом случае text пуст).
        /// </summary>
        public static bool TryGetAsciiString(this AxdrValue value, out string text)
        {
            text = string.Empty;
            if (!value.TryGetBytes(out byte[] bytes))
            {
                return false;
            }
            try
            {
                text = StrictAscii.GetString(bytes);
                return true;
            }
            catch (DecoderFallbackException)
            {
                return false;
            }
        }

        /// <summary>
        /// Преобразует значение любого типа в строку. Возвращает false, если преобразовать нельзя.
        /// </summary>
        /// <remarks>
        /// Целые и числа с плавающей точкой: десятичная запись с инвариантной культурой (Integer 20 -> "20").
        /// Boolean: "true"/"false". NullData: "null". DontCare: "dont-care".
        /// OctetString: ASCII; если есть байт выше 0x7F, результат false (данные не искажаются).
        /// VisibleString и Utf8String: их собственный текст.
        /// BitString: биты в порядке передачи, например "11111111101".
        /// DateTime, Date, Time: "2025-12-08 10:30:05.50 dev=-60 status=1", "2025-12-08", "10:30:05.50";
        /// не заданные поля (0xFF, год 0xFFFF, deviation 0x8000) записываются как "*", день недели не выводится.
        /// Array и CompactArray: "[1, 2, 3]". Structure: "{1, 2, 3}". Если не преобразуется хотя бы один
        /// вложенный элемент, результат false.
        /// При результате false параметр text равен пустой строке.
        /// </remarks>
        public static bool ConvertToString(this AxdrValue value, out string text)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }

            System.Globalization.CultureInfo culture = System.Globalization.CultureInfo.InvariantCulture;
            text = string.Empty;

            switch (value.Type)
            {
                case AxdrDataType.NullData:
                    text = "null";
                    return true;
                case AxdrDataType.DontCare:
                    text = "dont-care";
                    return true;
                case AxdrDataType.Boolean:
                    text = value.AsBoolean() ? "true" : "false";
                    return true;

                case AxdrDataType.Integer:
                case AxdrDataType.Bcd:
                case AxdrDataType.Long:
                case AxdrDataType.DoubleLong:
                case AxdrDataType.Long64:
                    text = value.AsInt64().ToString(culture);
                    return true;

                case AxdrDataType.Unsigned:
                case AxdrDataType.Enum:
                case AxdrDataType.LongUnsigned:
                case AxdrDataType.DoubleLongUnsigned:
                case AxdrDataType.Long64Unsigned:
                    text = value.AsUInt64().ToString(culture);
                    return true;

                case AxdrDataType.Float32:
                    // Через float, иначе 3.14159274f превратится в 3.1415927410125732.
                    text = ((float)value.AsDouble()).ToString(culture);
                    return true;
                case AxdrDataType.Float64:
                    text = value.AsDouble().ToString(culture);
                    return true;

                case AxdrDataType.OctetString:
                    return value.TryGetAsciiString(out text);
                case AxdrDataType.VisibleString:
                case AxdrDataType.Utf8String:
                    text = value.AsString();
                    return true;

                case AxdrDataType.BitString:
                    {
                        AxdrBitString bits = value.AsBitString();
                        StringBuilder builder = new StringBuilder(bits.BitCount);
                        for (int bitIndex = 0; bitIndex < bits.BitCount; bitIndex++)
                        {
                            bool isSet = (bits.Bytes[bitIndex / 8] & (0x80 >> (bitIndex % 8))) != 0;
                            builder.Append(isSet ? '1' : '0');
                        }
                        text = builder.ToString();
                        return true;
                    }

                case AxdrDataType.DateTime:
                    {
                        AxdrDateTime stamp = value.AsDateTime();
                        text = string.Format(
                            culture,
                            "{0}-{1}-{2} {3}:{4}:{5}.{6} dev={7} status={8}",
                            FormatField(stamp.Year, 0xFFFF, "D4"),
                            FormatField(stamp.Month, 0xFF, "D2"),
                            FormatField(stamp.DayOfMonth, 0xFF, "D2"),
                            FormatField(stamp.Hour, 0xFF, "D2"),
                            FormatField(stamp.Minute, 0xFF, "D2"),
                            FormatField(stamp.Second, 0xFF, "D2"),
                            FormatField(stamp.Hundredths, 0xFF, "D2"),
                            stamp.Deviation == short.MinValue ? "*" : stamp.Deviation.ToString(culture),
                            stamp.ClockStatus);
                        return true;
                    }
                case AxdrDataType.Date:
                    {
                        AxdrDate date = value.AsDate();
                        text = string.Format(
                            culture,
                            "{0}-{1}-{2}",
                            FormatField(date.Year, 0xFFFF, "D4"),
                            FormatField(date.Month, 0xFF, "D2"),
                            FormatField(date.DayOfMonth, 0xFF, "D2"));
                        return true;
                    }
                case AxdrDataType.Time:
                    {
                        AxdrTime time = value.AsTime();
                        text = string.Format(
                            culture,
                            "{0}:{1}:{2}.{3}",
                            FormatField(time.Hour, 0xFF, "D2"),
                            FormatField(time.Minute, 0xFF, "D2"),
                            FormatField(time.Second, 0xFF, "D2"),
                            FormatField(time.Hundredths, 0xFF, "D2"));
                        return true;
                    }

                case AxdrDataType.Array:
                case AxdrDataType.CompactArray:
                case AxdrDataType.Structure:
                    {
                        System.Collections.Generic.List<string> parts =
                            new System.Collections.Generic.List<string>(value.Children.Count);
                        foreach (AxdrValue child in value.Children)
                        {
                            if (!child.ConvertToString(out string childText))
                            {
                                return false;
                            }
                            parts.Add(childText);
                        }
                        bool isStructure = value.Type == AxdrDataType.Structure;
                        text = (isStructure ? "{" : "[") + string.Join(", ", parts) + (isStructure ? "}" : "]");
                        return true;
                    }

                default:
                    return false;
            }

            string FormatField(int number, int unspecified, string format) =>
                number == unspecified ? "*" : number.ToString(format, culture);
        }

        /// <summary>
        /// Строка из ASCII-байт для octet-string, visible-string и utf8-string.
        /// </summary>
        /// <param name="value">Значение A-XDR.</param>
        /// <param name="replaceInvalid">
        /// false (по умолчанию): байт выше 0x7F вызывает <see cref="FormatException"/>, данные не искажаются молча.
        /// true: такие байты заменяются на '?'.
        /// </param>
        /// <exception cref="InvalidOperationException">Значение не является байтовой строкой.</exception>
        /// <exception cref="FormatException">Есть байт выше 0x7F, а replaceInvalid равен false.</exception>
        public static string ToAsciiString(this AxdrValue value, bool replaceInvalid = false)
        {
            if (!value.TryGetBytes(out byte[] bytes))
            {
                throw new InvalidOperationException(
                    "Значение типа " + value.Type + " не является байтовой строкой");
            }
            if (replaceInvalid)
            {
                return Encoding.ASCII.GetString(bytes);
            }
            try
            {
                return StrictAscii.GetString(bytes);
            }
            catch (DecoderFallbackException error)
            {
                throw new FormatException(
                    "Байт 0x" + (error.BytesUnknown != null && error.BytesUnknown.Length > 0
                        ? error.BytesUnknown[0].ToString("X2")
                        : "??") + " не входит в ASCII (позиция " + error.Index + ")",
                    error);
            }
        }
    }
}
