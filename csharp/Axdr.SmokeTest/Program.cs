using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Axdr;

namespace Axdr.SmokeTest
{
    internal static class Program
    {
        private static int checkCount;
        private static int failureCount;

        private static void Check(bool condition, string name)
        {
            checkCount++;
            if (!condition)
            {
                failureCount++;
                Console.WriteLine("FAIL  " + name);
            }
        }

        private static void CheckEqual<TValue>(TValue actual, TValue expected, string name)
        {
            bool equal = EqualityComparer<TValue>.Default.Equals(actual, expected);
            Check(equal, name + (equal ? string.Empty : " (получено: " + actual + ", ожидалось: " + expected + ")"));
        }

        private static void CheckThrows<TException>(Action action, string name) where TException : Exception
        {
            try
            {
                action();
                Check(false, name + " (исключение не брошено)");
            }
            catch (TException)
            {
                Check(true, name);
            }
            catch (Exception other)
            {
                Check(false, name + " (брошено " + other.GetType().Name + ": " + other.Message + ")");
            }
        }

        private static AxdrException ExpectAxdrError(Action action, AxdrErrorCode expectedCode, string name)
        {
            try
            {
                action();
                Check(false, name + " (исключение не брошено)");
            }
            catch (AxdrException error)
            {
                CheckEqual(error.ErrorCode, expectedCode, name + ": код ошибки");
                Check(error.Message.Length > 0, name + ": сообщение не пустое");
                return error;
            }
            return new AxdrException(AxdrErrorCode.Ok, string.Empty);
        }

        private static void RoundTrip(string hex, string name)
        {
            AxdrValue parsed = AxdrCodec.ParseHex(hex);
            string encoded = AxdrCodec.ToHex(AxdrCodec.Encode(parsed));
            CheckEqual(encoded, hex.Replace(" ", string.Empty), name + ": разбор -> кодирование");
        }

        private static int Main()
        {
            Console.WriteLine("Нативная библиотека axdr " + AxdrCodec.NativeVersion);
            CheckEqual(Marshal.SizeOf<AxdrDateTime>(), 12, "размер AxdrDateTime");
            CheckEqual(Marshal.SizeOf<AxdrDate>(), 5, "размер AxdrDate");
            CheckEqual(Marshal.SizeOf<AxdrTime>(), 4, "размер AxdrTime");

            TestDemoStructure();
            TestScalars();
            TestBuilders();
            TestCompactArray();
            TestErrors();
            TestLimits();
            TestWrongAccessors();
            TestThreads();
            TestGarbageCollectionPressure();

            Console.WriteLine();
            Console.WriteLine(failureCount == 0
                ? "ВСЕ ПРОВЕРКИ ПРОЙДЕНЫ (" + checkCount + ")"
                : "ОШИБОК: " + failureCount + " из " + checkCount);
            return failureCount == 0 ? 0 : 1;
        }

        private static void TestDemoStructure()
        {
            const string hex = "02 04 12 00 0A 09 03 41 42 43 11 05 01 02 10 FF FE 10 01 2C";
            AxdrValue root = AxdrCodec.ParseHex(hex);

            CheckEqual(root.Type, AxdrDataType.Structure, "демо: тип корня");
            CheckEqual(root.Children.Count, 4, "демо: число полей");
            CheckEqual(root.Children[0].AsUInt64(), 10UL, "демо: long-unsigned");
            CheckEqual(AxdrCodec.ToHex(root.Children[1].AsBytes()), "414243", "демо: octet-string");
            CheckEqual(root.Children[2].AsUInt64(), 5UL, "демо: unsigned");
            CheckEqual(root.Children[3].Children[0].AsInt64(), -2L, "демо: long -2");
            CheckEqual(root.Children[3].Children[1].AsInt64(), 300L, "демо: long 300");
            RoundTrip(hex, "демо");

            Console.WriteLine("Разбор:");
            Console.Write(root);
        }

        private static void TestScalars()
        {
            AxdrValue nullValue = AxdrCodec.ParseHex("00");
            CheckEqual(nullValue.Type, AxdrDataType.NullData, "null-data");

            CheckEqual(AxdrCodec.ParseHex("03 01").AsBoolean(), true, "boolean true");
            CheckEqual(AxdrCodec.ParseHex("03 00").AsBoolean(), false, "boolean false");
            CheckEqual(AxdrCodec.ParseHex("05 80 00 00 00").AsInt64(), (long)int.MinValue, "double-long min");
            CheckEqual(AxdrCodec.ParseHex("06 FF FF FF FF").AsUInt64(), (ulong)uint.MaxValue, "double-long-unsigned max");
            CheckEqual(AxdrCodec.ParseHex("0F 80").AsInt64(), -128L, "integer -128");
            CheckEqual(AxdrCodec.ParseHex("10 80 00").AsInt64(), -32768L, "long min");
            CheckEqual(AxdrCodec.ParseHex("11 FF").AsUInt64(), 255UL, "unsigned 255");
            CheckEqual(AxdrCodec.ParseHex("12 FF FF").AsUInt64(), 65535UL, "long-unsigned 65535");
            CheckEqual(AxdrCodec.ParseHex("14 80 00 00 00 00 00 00 00").AsInt64(), long.MinValue, "long64 min");
            CheckEqual(AxdrCodec.ParseHex("15 FF FF FF FF FF FF FF FF").AsUInt64(), ulong.MaxValue, "long64-unsigned max");
            CheckEqual(AxdrCodec.ParseHex("16 07").AsUInt64(), 7UL, "enum");
            CheckEqual(AxdrCodec.ParseHex("0D 12").AsInt64(), 18L, "bcd");

            CheckEqual((float)AxdrCodec.ParseHex("17 40 49 0F DB").AsDouble(), 3.14159274f, "float32");
            CheckEqual(AxdrCodec.ParseHex("18 40 09 21 FB 54 44 2D 18").AsDouble(), Math.PI, "float64");

            CheckEqual(AxdrCodec.ParseHex("0A 03 61 62 63").AsString(), "abc", "visible-string");
            CheckEqual(AxdrCodec.ParseHex("0C 02 D0 96").AsString(), "Ж", "utf8-string (кириллица)");
            CheckEqual(AxdrCodec.ParseHex("09 00").AsBytes().Length, 0, "пустой octet-string");
            CheckEqual(AxdrCodec.ParseHex("0A 00").AsString(), string.Empty, "пустой visible-string");

            AxdrBitString bits = AxdrCodec.ParseHex("04 0B FF A0").AsBitString();
            CheckEqual(bits.BitCount, 11, "bit-string: число бит");
            CheckEqual(AxdrCodec.ToHex(bits.Bytes), "FFA0", "bit-string: байты");

            AxdrDateTime stamp = AxdrCodec.ParseHex("19 07 E9 0C 08 02 0A 1E 05 32 FF C4 01").AsDateTime();
            CheckEqual((int)stamp.Year, 2025, "date-time: год");
            CheckEqual((int)stamp.Month, 12, "date-time: месяц");
            CheckEqual((int)stamp.Hour, 10, "date-time: час");
            CheckEqual((int)stamp.Hundredths, 50, "date-time: сотые");
            CheckEqual((int)stamp.Deviation, -60, "date-time: deviation");
            CheckEqual((int)stamp.ClockStatus, 1, "date-time: статус");
            AxdrDate date = AxdrCodec.ParseHex("1A 07 E9 0C 08 02").AsDate();
            CheckEqual((int)date.DayOfWeek, 2, "date: день недели");
            AxdrTime time = AxdrCodec.ParseHex("1B 0A 1E 05 32").AsTime();
            CheckEqual((int)time.Minute, 30, "time: минуты");

            foreach (string hex in new[]
            {
                "00", "03 01", "04 0B FF A0", "05 FF FF FF FE", "06 00 01 00 00", "09 03 41 42 43",
                "0A 03 61 62 63", "0C 02 D0 96", "0D 12", "0F 80", "10 FF FE", "11 05", "12 01 2C",
                "14 FF FF FF FF FF FF FF FE", "15 00 00 00 01 00 00 00 00", "16 07", "17 40 49 0F DB",
                "18 40 09 21 FB 54 44 2D 18", "19 07 E9 0C 08 02 0A 1E 00 00 FF C4 00",
                "1A 07 E9 0C 08 02", "1B 0A 1E 00 00", "FF",
            })
            {
                RoundTrip(hex, "скаляр " + hex);
            }

            string longHex = "09 81 82" + string.Concat(Enumerable.Repeat(" AA", 130));
            CheckEqual(AxdrCodec.ParseHex(longHex).AsBytes().Length, 130, "octet-string 130 байт");
            RoundTrip(longHex, "octet-string 130 байт");
        }

        private static void TestBuilders()
        {
            AxdrValue demo = AxdrValue.CreateStructure(new[]
            {
                AxdrValue.CreateLongUnsigned(10),
                AxdrValue.CreateOctetString(new byte[] { 0x41, 0x42, 0x43 }),
                AxdrValue.CreateUnsigned(5),
                AxdrValue.CreateArray(new[] { AxdrValue.CreateLong(-2), AxdrValue.CreateLong(300) }),
            });
            CheckEqual(
                AxdrCodec.ToHex(AxdrCodec.Encode(demo)),
                "020412000A09034142431105010210FFFE10012C",
                "сборка демо-структуры");

            AxdrValue everything = AxdrValue.CreateStructure(new[]
            {
                AxdrValue.CreateNull(),
                AxdrValue.CreateBoolean(true),
                AxdrValue.CreateInteger(-128),
                AxdrValue.CreateBcd(0x12),
                AxdrValue.CreateDoubleLong(int.MinValue),
                AxdrValue.CreateLong64(long.MinValue),
                AxdrValue.CreateEnum(7),
                AxdrValue.CreateDoubleLongUnsigned(uint.MaxValue),
                AxdrValue.CreateLong64Unsigned(ulong.MaxValue),
                AxdrValue.CreateFloat32(3.14159274f),
                AxdrValue.CreateFloat64(Math.PI),
                AxdrValue.CreateVisibleString("abc"),
                AxdrValue.CreateUtf8String("Ж"),
                AxdrValue.CreateBitString(new byte[] { 0xFF, 0xA0 }, 11),
                AxdrValue.CreateDateTime(new AxdrDateTime
                {
                    Year = 2025, Month = 12, DayOfMonth = 8, DayOfWeek = 2, Hour = 10, Minute = 30, Deviation = -60,
                }),
                AxdrValue.CreateDate(new AxdrDate { Year = 2025, Month = 12, DayOfMonth = 8, DayOfWeek = 2 }),
                AxdrValue.CreateTime(new AxdrTime { Hour = 10, Minute = 30 }),
                AxdrValue.CreateDontCare(),
            });
            byte[] encoded = AxdrCodec.Encode(everything);
            AxdrValue reparsed = AxdrCodec.Parse(encoded);
            CheckEqual(reparsed.Children.Count, 18, "сборка: число полей после повторного разбора");
            CheckEqual(AxdrCodec.ToHex(AxdrCodec.Encode(reparsed)), AxdrCodec.ToHex(encoded), "сборка: стабильность кодирования");
            CheckEqual(reparsed.Children[4].AsInt64(), (long)int.MinValue, "сборка: double-long min");
            CheckEqual(reparsed.Children[12].AsString(), "Ж", "сборка: utf8");

            CheckThrows<ArgumentException>(() => AxdrValue.CreateVisibleString("Ж"), "visible-string отвергает символы выше U+00FF");
            CheckThrows<ArgumentException>(() => AxdrValue.CreateBitString(new byte[] { 0xFF }, 16), "bit-string с неверным размером");
            CheckThrows<ArgumentNullException>(() => AxdrValue.CreateOctetString(null!), "octet-string из null");
            CheckThrows<ArgumentNullException>(() => AxdrValue.CreateArray(null!), "массив из null");

            // Изменение исходного массива не влияет на значение (копирование при создании).
            byte[] source = { 1, 2, 3 };
            AxdrValue copy = AxdrValue.CreateOctetString(source);
            source[0] = 99;
            CheckEqual(copy.AsBytes()[0], (byte)1, "значение неизменяемо после создания");
        }

        private static void TestCompactArray()
        {
            const string homogeneous = "13 02 02 11 12 06 01 00 0A 02 00 14";
            AxdrValue parsed = AxdrCodec.ParseHex(homogeneous);
            CheckEqual(parsed.Type, AxdrDataType.CompactArray, "compact-array: тип");
            CheckEqual(parsed.Children.Count, 2, "compact-array: число элементов");
            CheckEqual(parsed.Children[1].Children[1].AsUInt64(), 20UL, "compact-array: значение");
            CheckEqual(AxdrCodec.ToHex(parsed.CompactDescription!), "02021112", "compact-array: описание");
            RoundTrip(homogeneous, "compact-array");

            RoundTrip("13 0A 05 02 61 62 01 63", "compact-array строк переменной длины");
            RoundTrip("13 01 00 02 11 04 01 02 03 04", "compact-array массивов");

            // Пустой compact-array: описание сохраняется при разборе и подставляется при кодировании.
            AxdrValue empty = AxdrCodec.ParseHex("13 12 00");
            CheckEqual(empty.Children.Count, 0, "пустой compact-array");
            CheckEqual(AxdrCodec.ToHex(empty.CompactDescription!), "12", "пустой compact-array: описание");
            RoundTrip("13 12 00", "пустой compact-array");

            // Собранный вручную: описание выводится из элементов.
            AxdrValue built = AxdrValue.CreateCompactArray(new[]
            {
                AxdrValue.CreateLongUnsigned(1), AxdrValue.CreateLongUnsigned(2), AxdrValue.CreateLongUnsigned(3),
            });
            CheckEqual(AxdrCodec.ToHex(AxdrCodec.Encode(built)), "131206000100020003", "compact-array из элементов");

            ExpectAxdrError(
                () => AxdrCodec.Encode(AxdrValue.CreateCompactArray(Array.Empty<AxdrValue>())),
                AxdrErrorCode.Encode,
                "пустой compact-array без описания");
            CheckEqual(
                AxdrCodec.ToHex(AxdrCodec.Encode(AxdrValue.CreateCompactArray(Array.Empty<AxdrValue>(), new byte[] { 0x11 }))),
                "131100",
                "пустой compact-array с явным описанием");
            ExpectAxdrError(
                () => AxdrCodec.Encode(AxdrValue.CreateCompactArray(new[]
                {
                    AxdrValue.CreateUnsigned(1), AxdrValue.CreateLongUnsigned(2),
                })),
                AxdrErrorCode.Encode,
                "compact-array из элементов разной формы");
        }

        private static void TestErrors()
        {
            AxdrException truncated = ExpectAxdrError(() => AxdrCodec.ParseHex("09 05 41 42"), AxdrErrorCode.Parse, "обрезанные данные");
            Check(truncated.Message.Contains("Неожиданный конец данных"), "сообщение об ошибке в UTF-8 читается корректно: " + truncated.Message);

            ExpectAxdrError(() => AxdrCodec.ParseHex(string.Empty), AxdrErrorCode.Parse, "пустые данные");
            ExpectAxdrError(() => AxdrCodec.ParseHex("63"), AxdrErrorCode.Parse, "неизвестный тег");
            ExpectAxdrError(() => AxdrCodec.ParseHex("11 05 00"), AxdrErrorCode.Parse, "лишние байты");
            ExpectAxdrError(() => AxdrCodec.ParseHex("09 80"), AxdrErrorCode.Parse, "недопустимая форма длины");
            ExpectAxdrError(() => AxdrCodec.ParseHex("01 84 FF FF FF FF"), AxdrErrorCode.Parse, "огромный счётчик элементов");
            ExpectAxdrError(() => AxdrCodec.ParseHex("13 13 00"), AxdrErrorCode.Parse, "compact-array в описании типа");

            CheckThrows<ArgumentNullException>(() => AxdrCodec.Parse(null!), "Parse(null)");
            CheckThrows<ArgumentNullException>(() => AxdrCodec.Encode(null!), "Encode(null)");
            CheckThrows<FormatException>(() => AxdrCodec.ParseHex("ZZ"), "некорректный hex");
            CheckThrows<FormatException>(() => AxdrCodec.ParseHex("0"), "нечётное число hex-цифр");

            // После ошибки библиотека остаётся работоспособной.
            CheckEqual(AxdrCodec.ParseHex("11 05").AsUInt64(), 5UL, "работоспособность после ошибки");
        }

        private static void TestLimits()
        {
            // 32 контейнера + лист = 33 уровня: допустимый предел.
            string accepted = string.Concat(Enumerable.Repeat("01 01 ", 32)) + "00";
            AxdrValue deep = AxdrCodec.ParseHex(accepted);
            RoundTrip(accepted, "вложенность на пределе");
            int levels = 0;
            for (AxdrValue current = deep; current.Children.Count > 0; current = current.Children[0])
            {
                levels++;
            }
            CheckEqual(levels, 32, "вложенность на пределе: глубина дерева");

            string tooDeep = string.Concat(Enumerable.Repeat("01 01 ", 33)) + "00";
            ExpectAxdrError(() => AxdrCodec.ParseHex(tooDeep), AxdrErrorCode.Parse, "вложенность на 1 больше предела");
            ExpectAxdrError(
                () => AxdrCodec.ParseHex(string.Concat(Enumerable.Repeat("01 01 ", 100000)) + "00"),
                AxdrErrorCode.Parse,
                "вложенность 100000 без переполнения стека");

            AxdrValue value = AxdrValue.CreateNull();
            for (int level = 0; level < 32; level++)
            {
                value = AxdrValue.CreateArray(new[] { value });
            }
            CheckEqual(AxdrValue.MaxHeight, 33, "константа MaxHeight");
            AxdrValue builtDeep = value;
            CheckThrows<ArgumentException>(() => AxdrValue.CreateArray(new[] { builtDeep }), "сборка вложенности выше предела");
            CheckEqual(AxdrCodec.Encode(value).Length, 32 * 2 + 1, "кодирование вложенности на пределе");
        }

        private static void TestWrongAccessors()
        {
            AxdrValue unsignedValue = AxdrCodec.ParseHex("11 05");
            CheckThrows<InvalidOperationException>(() => unsignedValue.AsInt64(), "AsInt64 для unsigned");
            CheckThrows<InvalidOperationException>(() => unsignedValue.AsBoolean(), "AsBoolean для unsigned");
            CheckThrows<InvalidOperationException>(() => unsignedValue.AsString(), "AsString для unsigned");
            CheckThrows<InvalidOperationException>(() => unsignedValue.AsDateTime(), "AsDateTime для unsigned");
            CheckEqual(unsignedValue.Children.Count, 0, "у скаляра нет дочерних элементов");
            Check(unsignedValue.CompactDescription == null, "у скаляра нет описания compact-array");
        }

        private static void TestThreads()
        {
            const int threadCount = 8;
            const int iterations = 2000;
            int errors = 0;
            Parallel.For(0, threadCount, new ParallelOptions { MaxDegreeOfParallelism = threadCount }, worker =>
            {
                for (int iteration = 0; iteration < iterations; iteration++)
                {
                    try
                    {
                        AxdrValue parsed = AxdrCodec.ParseHex("02 04 12 00 0A 09 03 41 42 43 11 05 01 02 10 FF FE 10 01 2C");
                        if (AxdrCodec.ToHex(AxdrCodec.Encode(parsed)) != "020412000A09034142431105010210FFFE10012C")
                        {
                            Interlocked.Increment(ref errors);
                        }
                        try
                        {
                            AxdrCodec.ParseHex("09 05 41 42");
                            Interlocked.Increment(ref errors);
                        }
                        catch (AxdrException error)
                        {
                            // Текст ошибки хранится в потоке: чужие ошибки не должны подмешиваться.
                            if (error.ErrorCode != AxdrErrorCode.Parse || !error.Message.Contains("Неожиданный конец данных"))
                            {
                                Interlocked.Increment(ref errors);
                            }
                        }
                    }
                    catch (Exception)
                    {
                        Interlocked.Increment(ref errors);
                    }
                }
            });
            CheckEqual(errors, 0, "параллельный разбор, кодирование и ошибки в " + threadCount + " потоках");
        }

        private static void TestGarbageCollectionPressure()
        {
            // Многократные циклы с принудительной сборкой мусора: SafeHandle не должен ни течь, ни освобождать дважды.
            for (int round = 0; round < 50; round++)
            {
                for (int iteration = 0; iteration < 200; iteration++)
                {
                    AxdrValue parsed = AxdrCodec.ParseHex("13 02 02 11 12 06 01 00 0A 02 00 14");
                    AxdrCodec.Encode(parsed);
                    try
                    {
                        AxdrCodec.ParseHex("01 05 11 01");
                    }
                    catch (AxdrException)
                    {
                    }
                }
                GC.Collect();
                GC.WaitForPendingFinalizers();
            }
            Check(true, "нагрузка со сборкой мусора завершилась без сбоев");
        }
    }
}
