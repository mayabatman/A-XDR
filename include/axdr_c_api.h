/*
 * Плоский C-интерфейс библиотеки A-XDR (DLMS/COSEM) для вызова из C# (P/Invoke), C, Python и т. д.
 *
 * Правила:
 *  - Соглашение о вызовах: cdecl. Исключения C++ через границу не проходят.
 *  - Каждая функция, кроме *_free и axdr_get_version, возвращает код AxdrResult (0 = успех).
 *    Текст последней ошибки текущего потока (UTF-8): axdr_get_last_error.
 *  - Значения образуют дерево и описываются непрозрачным указателем AxdrValue*.
 *      * Указатели, которые вернули axdr_parse / axdr_value_create, принадлежат вызывающему
 *        и освобождаются через axdr_value_free (освобождается всё дерево).
 *      * Указатели из axdr_value_get_child и данные из axdr_value_get_bytes / get_bit_string
 *        принадлежат родительскому значению: они действуют, пока родитель жив и не изменяется.
 *  - axdr_value_add_child ВСЕГДА забирает владение дочерним значением, даже при ошибке.
 *    После вызова указатель child использовать нельзя.
 *  - Размеры и счётчики имеют тип uint32_t, поэтому ABI одинакова для 32- и 64-разрядных сборок.
 *  - Один и тот же объект нельзя одновременно изменять из нескольких потоков. Чтение одного
 *    неизменяемого дерева из нескольких потоков безопасно.
 */
#ifndef AXDR_C_API_H
#define AXDR_C_API_H

#include <stdint.h>
#include <export.h>

#if defined(_WIN32)
#ifndef AXDR_STATIC_DEFINE
#    define AXDR_API __declspec(dllexport)
#  else
#    define AXDR_API 
#  endif
#  define AXDR_CALL __cdecl
#else
#  define AXDR_API __attribute__((visibility("default")))
#  define AXDR_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Версия ABI: (major << 16) | (minor << 8) | patch. Несовместимые изменения увеличивают major. */
#define AXDR_VERSION_MAJOR 1
#define AXDR_VERSION_MINOR 0
#define AXDR_VERSION_PATCH 0

typedef enum AxdrResult {
    AXDR_OK = 0,
    AXDR_ERROR_PARSE = 1,             /* некорректные данные A-XDR */
    AXDR_ERROR_ENCODE = 2,            /* значение нельзя закодировать */
    AXDR_ERROR_OUT_OF_MEMORY = 3,
    AXDR_ERROR_INVALID_ARGUMENT = 4,  /* нулевой указатель, неизвестный тип и т. п. */
    AXDR_ERROR_TYPE_MISMATCH = 5,     /* операция не подходит типу значения */
    AXDR_ERROR_INDEX_OUT_OF_RANGE = 6,
    AXDR_ERROR_VALUE_OUT_OF_RANGE = 7,/* число не помещается в тип A-XDR */
    AXDR_ERROR_LIMIT_EXCEEDED = 8,    /* превышена допустимая вложенность */
    AXDR_ERROR_INTERNAL = 9
} AxdrResult;

/* Теги типов Data (совпадают с тегами в потоке A-XDR). */
typedef enum AxdrDataType {
    AXDR_TYPE_NULL_DATA = 0,
    AXDR_TYPE_ARRAY = 1,
    AXDR_TYPE_STRUCTURE = 2,
    AXDR_TYPE_BOOLEAN = 3,
    AXDR_TYPE_BIT_STRING = 4,
    AXDR_TYPE_DOUBLE_LONG = 5,
    AXDR_TYPE_DOUBLE_LONG_UNSIGNED = 6,
    AXDR_TYPE_OCTET_STRING = 9,
    AXDR_TYPE_VISIBLE_STRING = 10,
    AXDR_TYPE_UTF8_STRING = 12,
    AXDR_TYPE_BCD = 13,
    AXDR_TYPE_INTEGER = 15,
    AXDR_TYPE_LONG = 16,
    AXDR_TYPE_UNSIGNED = 17,
    AXDR_TYPE_LONG_UNSIGNED = 18,
    AXDR_TYPE_COMPACT_ARRAY = 19,
    AXDR_TYPE_LONG64 = 20,
    AXDR_TYPE_LONG64_UNSIGNED = 21,
    AXDR_TYPE_ENUM = 22,
    AXDR_TYPE_FLOAT32 = 23,
    AXDR_TYPE_FLOAT64 = 24,
    AXDR_TYPE_DATE_TIME = 25,
    AXDR_TYPE_DATE = 26,
    AXDR_TYPE_TIME = 27,
    AXDR_TYPE_DONT_CARE = 255
} AxdrDataType;

/* Структуры без выравнивания: размер и раскладка одинаковы в C++ и C#. */
#pragma pack(push, 1)
typedef struct AxdrDateTime {   /* 12 байт */
    uint16_t year;              /* 0xFFFF = не задано */
    uint8_t month;
    uint8_t dayOfMonth;
    uint8_t dayOfWeek;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t hundredths;
    int16_t deviation;          /* минуты; 0x8000 (INT16_MIN) = не задано */
    uint8_t clockStatus;
} AxdrDateTime;

typedef struct AxdrDate {       /* 5 байт */
    uint16_t year;
    uint8_t month;
    uint8_t dayOfMonth;
    uint8_t dayOfWeek;
} AxdrDate;

typedef struct AxdrTime {       /* 4 байта */
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t hundredths;
} AxdrTime;
#pragma pack(pop)

typedef struct AxdrValue AxdrValue;    /* узел дерева значений (непрозрачный) */
typedef struct AxdrBuffer AxdrBuffer;  /* буфер байт, принадлежащий библиотеке */

/* ---------- Служебные ---------- */

AXDR_API uint32_t AXDR_CALL axdr_get_version(void);

/* Копирует сообщение последней ошибки текущего потока (UTF-8, с завершающим нулём, если
 * capacity > 0). Возвращает полную длину сообщения в байтах без нуля; если она >= capacity,
 * сообщение усечено. Сообщение не очищается при успешных вызовах. */
AXDR_API uint32_t AXDR_CALL axdr_get_last_error(char* buffer, uint32_t capacity);

/* ---------- Разбор и кодирование ---------- */

/* Разбирает ровно одно значение; лишние байты после него считаются ошибкой.
 * При ошибке *outValue = NULL. */
AXDR_API int32_t AXDR_CALL axdr_parse(const uint8_t* data, uint32_t size, AxdrValue** outValue);

/* Кодирует дерево в A-XDR. Буфер освобождается через axdr_buffer_free. */
AXDR_API int32_t AXDR_CALL axdr_encode(const AxdrValue* value, AxdrBuffer** outBuffer);

AXDR_API const uint8_t* AXDR_CALL axdr_buffer_data(const AxdrBuffer* buffer);
AXDR_API uint32_t AXDR_CALL axdr_buffer_size(const AxdrBuffer* buffer);
AXDR_API void AXDR_CALL axdr_buffer_free(AxdrBuffer* buffer);

AXDR_API void AXDR_CALL axdr_value_free(AxdrValue* value);

/* ---------- Чтение ---------- */

AXDR_API int32_t AXDR_CALL axdr_value_get_type(const AxdrValue* value, int32_t* outType);

/* Для array, structure, compact-array. */
AXDR_API int32_t AXDR_CALL axdr_value_get_child_count(const AxdrValue* value, uint32_t* outCount);
AXDR_API int32_t AXDR_CALL axdr_value_get_child(const AxdrValue* value, uint32_t index,
                                                const AxdrValue** outChild);

AXDR_API int32_t AXDR_CALL axdr_value_get_bool(const AxdrValue* value, int32_t* outValue);

/* Знаковые: integer, bcd, long, double-long, long64. */
AXDR_API int32_t AXDR_CALL axdr_value_get_int64(const AxdrValue* value, int64_t* outValue);

/* Беззнаковые: unsigned, enum, long-unsigned, double-long-unsigned, long64-unsigned. */
AXDR_API int32_t AXDR_CALL axdr_value_get_uint64(const AxdrValue* value, uint64_t* outValue);

/* float32 (без потери точности) и float64. */
AXDR_API int32_t AXDR_CALL axdr_value_get_double(const AxdrValue* value, double* outValue);

/* octet-string, visible-string, utf8-string. При *outSize == 0 указатель может быть NULL. */
AXDR_API int32_t AXDR_CALL axdr_value_get_bytes(const AxdrValue* value, const uint8_t** outData,
                                                uint32_t* outSize);

AXDR_API int32_t AXDR_CALL axdr_value_get_bit_string(const AxdrValue* value,
                                                     const uint8_t** outData,
                                                     uint32_t* outByteCount, uint32_t* outBitCount);

AXDR_API int32_t AXDR_CALL axdr_value_get_date_time(const AxdrValue* value, AxdrDateTime* outValue);
AXDR_API int32_t AXDR_CALL axdr_value_get_date(const AxdrValue* value, AxdrDate* outValue);
AXDR_API int32_t AXDR_CALL axdr_value_get_time(const AxdrValue* value, AxdrTime* outValue);

/* Описание типа элементов compact-array в формате A-XDR (TypeDescription).
 * Если описания нет, *outBuffer = NULL. */
AXDR_API int32_t AXDR_CALL axdr_value_get_compact_description(const AxdrValue* value,
                                                              AxdrBuffer** outBuffer);

/* ---------- Создание и изменение ---------- */

/* Создаёт значение заданного типа: скаляр со значением по умолчанию либо пустой контейнер. */
AXDR_API int32_t AXDR_CALL axdr_value_create(int32_t type, AxdrValue** outValue);

/* Добавляет child в конец parent (array, structure, compact-array). Забирает владение child. */
AXDR_API int32_t AXDR_CALL axdr_value_add_child(AxdrValue* parent, AxdrValue* child);

AXDR_API int32_t AXDR_CALL axdr_value_set_bool(AxdrValue* value, int32_t newValue);
AXDR_API int32_t AXDR_CALL axdr_value_set_int64(AxdrValue* value, int64_t newValue);
AXDR_API int32_t AXDR_CALL axdr_value_set_uint64(AxdrValue* value, uint64_t newValue);
AXDR_API int32_t AXDR_CALL axdr_value_set_double(AxdrValue* value, double newValue);
AXDR_API int32_t AXDR_CALL axdr_value_set_bytes(AxdrValue* value, const uint8_t* data,
                                                uint32_t size);
AXDR_API int32_t AXDR_CALL axdr_value_set_bit_string(AxdrValue* value, const uint8_t* data,
                                                     uint32_t byteCount, uint32_t bitCount);
AXDR_API int32_t AXDR_CALL axdr_value_set_date_time(AxdrValue* value, const AxdrDateTime* newValue);
AXDR_API int32_t AXDR_CALL axdr_value_set_date(AxdrValue* value, const AxdrDate* newValue);
AXDR_API int32_t AXDR_CALL axdr_value_set_time(AxdrValue* value, const AxdrTime* newValue);

/* Явно задаёт описание типа элементов compact-array (нужно для пустого compact-array;
 * иначе описание выводится из первого элемента). */
AXDR_API int32_t AXDR_CALL axdr_value_set_compact_description(AxdrValue* value,
                                                              const uint8_t* data, uint32_t size);

#ifdef __cplusplus
}  /* extern "C" */
#endif

#endif /* AXDR_C_API_H */
