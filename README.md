# axdr: A-XDR (DLMS/COSEM) как DLL для C#

```
include/axdr_parser.h     C++-ядро (header-only): разбор и кодирование A-XDR
include/axdr_c_api.h      плоский C-интерфейс: контракт DLL (33 функции)
src/axdr_c_api.cpp        реализация C API
csharp/Axdr.Net           обёртка для C# (P/Invoke + объектная модель), net8.0
csharp/Axdr.SmokeTest     консольные проверки C#-обёртки против настоящей DLL
tests/                    GoogleTest: ядро (test_xdr.cpp) и C API (test_c_api.cpp)
```

## Сборка нативной библиотеки

Windows (Visual Studio 2022, из «Developer Command Prompt»):

```
cmake -S . -B build -A x64 -DAXDR_STATIC_RUNTIME=ON
cmake --build build --config Release
```

Результат: `build\Release\axdr.dll`. Для 32-разрядного процесса используйте `-A Win32`.
Разрядность DLL должна совпадать с разрядностью процесса .NET (для AnyCPU на 64-разрядной ОС это x64).
`AXDR_STATIC_RUNTIME=ON` статически связывает C++ runtime, и DLL не требует VC++ Redistributable.

Linux/macOS: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build` даёт `libaxdr.so` / `libaxdr.dylib`.

Тесты (нужен GoogleTest): добавьте `-DAXDR_BUILD_TESTS=ON`, затем `ctest --test-dir build -C Release`.

## Использование из C#

Подключите проект `Axdr.Net` и положите `axdr.dll` рядом с исполняемым файлом
(или соберите с `-p:AxdrNativeLibrary=путь\к\axdr.dll`, если используете проект SmokeTest).

```csharp
using Axdr;

// Разбор
AxdrValue value = AxdrCodec.ParseHex("02 03 12 00 0A 09 03 41 42 43 11 05");
ushort first = (ushort)value.Children[0].AsUInt64();
string text = value.Children[1].AsString();

// Сборка и кодирование
AxdrValue built = AxdrValue.CreateStructure(new[]
{
    AxdrValue.CreateLongUnsigned(10),
    AxdrValue.CreateOctetString(new byte[] { 0x41, 0x42, 0x43 }),
});
byte[] bytes = AxdrCodec.Encode(built);

// Ошибки
try { AxdrCodec.ParseHex("09 05 41 42"); }
catch (AxdrException error) { Console.WriteLine($"{error.ErrorCode}: {error.Message}"); }
```

## Важные детали контракта

- Соглашение о вызовах: **cdecl** (в C# указано явно). Исключения C++ границу не пересекают:
  все функции возвращают код `AxdrResult`, текст ошибки (UTF-8) доступен через `axdr_get_last_error` для текущего потока.
- Дерево значений принадлежит вызывающему и освобождается одной функцией `axdr_value_free`.
  `axdr_value_add_child` **всегда** забирает владение дочерним значением, даже при ошибке.
- Размеры и счётчики имеют тип `uint32_t`, ABI одинакова для x86 и x64.
- Структуры `AxdrDateTime`, `AxdrDate`, `AxdrTime` упакованы без выравнивания (12, 5 и 4 байта).
- Версия ABI проверяется при первом вызове из C#; несовместимая major-версия даёт `AxdrException`.
- Предел вложенности: 33 уровня (контейнеры + лист). Он одинаков для разбора, кодирования и сборки значений.
- Исходники в UTF-8, MSVC собирается с `/utf-8` (задано в CMakeLists.txt).
- Значения date-time передаются как есть, без пересчёта в `System.DateTime`: «не задано» кодируется
  специальными значениями, а знак `deviation` в COSEM противоположен привычному смещению от UTC.
