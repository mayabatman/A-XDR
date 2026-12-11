using System;
using System.Text;

namespace Axdr
{
    /// <summary>Разбор и кодирование A-XDR (DLMS/COSEM) через нативную библиотеку axdr.</summary>
    public static class AxdrCodec
    {
        /// <summary>Версия нативной библиотеки (major.minor.patch).</summary>
        public static Version NativeVersion
        {
            get
            {
                uint version = NativeMethods.axdr_get_version();
                return new Version((int)(version >> 16), (int)((version >> 8) & 0xFF), (int)(version & 0xFF));
            }
        }

        /// <summary>
        /// Разбирает ровно одно значение A-XDR. Лишние байты после значения считаются ошибкой.
        /// </summary>
        /// <exception cref="AxdrException">Данные некорректны.</exception>
        public static AxdrValue Parse(byte[] data, uint length = 0)
        {
            if (data == null)
            {
                throw new ArgumentNullException(nameof(data));
            }
            NativeMethods.EnsureCompatible();
            NativeMethods.Check(NativeMethods.axdr_parse(data, length == 0 ? (uint)data.Length : length, out ValueHandle handle));
            using (handle)
            {
                return AxdrValue.FromNative(handle.DangerousGetHandle());
            }
        }
        /// <summary>Разбирает hex-строку (пробелы допустимы), например "02 03 12 00 0A".</summary>
        public static AxdrValue ParseHex(string hex) => Parse(FromHex(hex));

        /// <summary>Кодирует значение в A-XDR. Длины пишутся в минимальной (каноничной) форме.</summary>
        /// <exception cref="AxdrException">Значение нельзя закодировать.</exception>
        public static byte[] Encode(AxdrValue value)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }
            NativeMethods.EnsureCompatible();
            using (ValueHandle native = value.ToNative())
            {
                NativeMethods.Check(NativeMethods.axdr_encode(native, out BufferHandle buffer));
                using (buffer)
                {
                    return NativeMethods.CopyBytes(
                        NativeMethods.axdr_buffer_data(buffer), NativeMethods.axdr_buffer_size(buffer));
                }
            }
        }

        public static string ToHex(byte[] bytes)
        {
            if (bytes == null)
            {
                throw new ArgumentNullException(nameof(bytes));
            }
            StringBuilder builder = new StringBuilder(bytes.Length * 2);
            foreach (byte item in bytes)
            {
                builder.Append(item.ToString("X2"));
            }
            return builder.ToString();
        }

        public static byte[] FromHex(string hex)
        {
            if (hex == null)
            {
                throw new ArgumentNullException(nameof(hex));
            }
            StringBuilder digits = new StringBuilder(hex.Length);
            foreach (char symbol in hex)
            {
                if (Uri.IsHexDigit(symbol))
                {
                    digits.Append(symbol);
                }
                else if (!char.IsWhiteSpace(symbol))
                {
                    throw new FormatException("Недопустимый символ в hex-строке: '" + symbol + "'");
                }
            }
            if (digits.Length % 2 != 0)
            {
                throw new FormatException("Нечётное число hex-цифр");
            }
            byte[] result = new byte[digits.Length / 2];
            for (int index = 0; index < result.Length; index++)
            {
                result[index] = Convert.ToByte(digits.ToString(index * 2, 2), 16);
            }
            return result;
        }
    }
}
