using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Axdr
{
    /// <summary>Владеющий дескриптор дерева значений (освобождает всё дерево).</summary>
    internal sealed class ValueHandle : SafeHandle
    {
        public ValueHandle() : base(IntPtr.Zero, true)
        {
        }

        public override bool IsInvalid => handle == IntPtr.Zero;

        protected override bool ReleaseHandle()
        {
            NativeMethods.axdr_value_free(handle);
            return true;
        }
    }

    /// <summary>Владеющий дескриптор буфера байт нативной библиотеки.</summary>
    internal sealed class BufferHandle : SafeHandle
    {
        public BufferHandle() : base(IntPtr.Zero, true)
        {
        }

        public override bool IsInvalid => handle == IntPtr.Zero;

        protected override bool ReleaseHandle()
        {
            NativeMethods.axdr_buffer_free(handle);
            return true;
        }
    }

    internal static class NativeMethods
    {
        // Windows: axdr.dll, Linux: libaxdr.so, macOS: libaxdr.dylib (имя подбирается автоматически).
        private const string LibraryName = "Resources/dll/axdr";
        private const int ExpectedMajorVersion = 1;

        private static volatile bool versionChecked;

        // ---------- Служебные ----------

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint axdr_get_version();

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint axdr_get_last_error(byte[]? buffer, uint capacity);

        // ---------- Разбор и кодирование ----------

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_parse(byte[]? data, uint size, out ValueHandle value);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_encode(ValueHandle value, out BufferHandle buffer);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr axdr_buffer_data(BufferHandle buffer);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint axdr_buffer_size(BufferHandle buffer);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, EntryPoint = "axdr_buffer_free")]
        internal static extern void axdr_buffer_free(IntPtr buffer);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, EntryPoint = "axdr_value_free")]
        internal static extern void axdr_value_free(IntPtr value);

        // ---------- Чтение (значения заимствованы у владельца, поэтому IntPtr) ----------

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_type(IntPtr value, out int type);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_child_count(IntPtr value, out uint count);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_child(IntPtr value, uint index, out IntPtr child);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_bool(IntPtr value, out int result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_int64(IntPtr value, out long result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_uint64(IntPtr value, out ulong result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_double(IntPtr value, out double result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_bytes(IntPtr value, out IntPtr data, out uint size);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_bit_string(
            IntPtr value, out IntPtr data, out uint byteCount, out uint bitCount);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_date_time(IntPtr value, out AxdrDateTime result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_date(IntPtr value, out AxdrDate result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_time(IntPtr value, out AxdrTime result);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_get_compact_description(IntPtr value, out BufferHandle buffer);

        // ---------- Создание и изменение ----------

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_create(int type, out ValueHandle value);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_add_child(ValueHandle parent, ValueHandle child);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_bool(ValueHandle value, int newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_int64(ValueHandle value, long newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_uint64(ValueHandle value, ulong newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_double(ValueHandle value, double newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_bytes(ValueHandle value, byte[]? data, uint size);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_bit_string(
            ValueHandle value, byte[]? data, uint byteCount, uint bitCount);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_date_time(ValueHandle value, ref AxdrDateTime newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_date(ValueHandle value, ref AxdrDate newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_time(ValueHandle value, ref AxdrTime newValue);

        [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int axdr_value_set_compact_description(ValueHandle value, byte[]? data, uint size);

        // ---------- Помощники ----------

        /// <summary>Проверяет, что загружена совместимая по ABI версия библиотеки (один раз за процесс).</summary>
        internal static void EnsureCompatible()
        {
            if (versionChecked)
            {
                return;
            }
            uint version = axdr_get_version();
            int major = (int)(version >> 16);
            if (major != ExpectedMajorVersion)
            {
                throw new AxdrException(
                    AxdrErrorCode.Internal,
                    "Несовместимая версия нативной библиотеки axdr: загружена " + major +
                    ".x, ожидается " + ExpectedMajorVersion + ".x");
            }
            versionChecked = true;
        }

        /// <summary>Бросает <see cref="AxdrException"/> с текстом последней ошибки потока, если code != 0.</summary>
        internal static void Check(int code)
        {
            if (code == 0)
            {
                return;
            }
            throw new AxdrException((AxdrErrorCode)code, ReadLastErrorMessage());
        }

        private static string ReadLastErrorMessage()
        {
            byte[] buffer = new byte[512];
            uint length = axdr_get_last_error(buffer, (uint)buffer.Length);
            if (length >= buffer.Length)
            {
                buffer = new byte[length + 1];
                length = axdr_get_last_error(buffer, (uint)buffer.Length);
            }
            int usable = (int)Math.Min(length, (uint)(buffer.Length - 1));
            return Encoding.UTF8.GetString(buffer, 0, usable);
        }

        /// <summary>Копирует байты из нативной памяти; size == 0 даёт пустой массив.</summary>
        internal static byte[] CopyBytes(IntPtr data, uint size)
        {
            if (size == 0)
            {
                return Array.Empty<byte>();
            }
            if (size > int.MaxValue)
            {
                throw new AxdrException(AxdrErrorCode.LimitExceeded, "Размер данных превышает 2 ГБ");
            }
            byte[] result = new byte[size];
            Marshal.Copy(data, result, 0, (int)size);
            return result;
        }
    }
}
