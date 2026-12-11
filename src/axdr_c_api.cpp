// Реализация плоского C API поверх axdr_parser.h. Исходники в кодировке UTF-8
// (для MSVC нужен флаг /utf-8, он задан в CMakeLists.txt).

#include "axdr_c_api.h"
#include "axdr_parser.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <vector>

struct AxdrBuffer {
    std::vector<uint8_t> bytes;
};

namespace {

// ---------- Проверки совпадения ABI с внутренним представлением ----------

static_assert(sizeof(AxdrDateTime) == 12, "AxdrDateTime должен занимать 12 байт");
static_assert(sizeof(AxdrDate) == 5, "AxdrDate должен занимать 5 байт");
static_assert(sizeof(AxdrTime) == 4, "AxdrTime должен занимать 4 байта");

#define AXDR_CHECK_TYPE(code, name) \
    static_assert(static_cast<int>(axdr::DataType::name) == (code), "Тег " #name)
AXDR_CHECK_TYPE(AXDR_TYPE_NULL_DATA, NullData);
AXDR_CHECK_TYPE(AXDR_TYPE_ARRAY, Array);
AXDR_CHECK_TYPE(AXDR_TYPE_STRUCTURE, Structure);
AXDR_CHECK_TYPE(AXDR_TYPE_BOOLEAN, Boolean);
AXDR_CHECK_TYPE(AXDR_TYPE_BIT_STRING, BitString);
AXDR_CHECK_TYPE(AXDR_TYPE_DOUBLE_LONG, DoubleLong);
AXDR_CHECK_TYPE(AXDR_TYPE_DOUBLE_LONG_UNSIGNED, DoubleLongUnsigned);
AXDR_CHECK_TYPE(AXDR_TYPE_OCTET_STRING, OctetString);
AXDR_CHECK_TYPE(AXDR_TYPE_VISIBLE_STRING, VisibleString);
AXDR_CHECK_TYPE(AXDR_TYPE_UTF8_STRING, Utf8String);
AXDR_CHECK_TYPE(AXDR_TYPE_BCD, Bcd);
AXDR_CHECK_TYPE(AXDR_TYPE_INTEGER, Integer);
AXDR_CHECK_TYPE(AXDR_TYPE_LONG, Long);
AXDR_CHECK_TYPE(AXDR_TYPE_UNSIGNED, Unsigned);
AXDR_CHECK_TYPE(AXDR_TYPE_LONG_UNSIGNED, LongUnsigned);
AXDR_CHECK_TYPE(AXDR_TYPE_COMPACT_ARRAY, CompactArray);
AXDR_CHECK_TYPE(AXDR_TYPE_LONG64, Long64);
AXDR_CHECK_TYPE(AXDR_TYPE_LONG64_UNSIGNED, Long64Unsigned);
AXDR_CHECK_TYPE(AXDR_TYPE_ENUM, Enum);
AXDR_CHECK_TYPE(AXDR_TYPE_FLOAT32, Float32);
AXDR_CHECK_TYPE(AXDR_TYPE_FLOAT64, Float64);
AXDR_CHECK_TYPE(AXDR_TYPE_DATE_TIME, DateTime);
AXDR_CHECK_TYPE(AXDR_TYPE_DATE, Date);
AXDR_CHECK_TYPE(AXDR_TYPE_TIME, Time);
AXDR_CHECK_TYPE(AXDR_TYPE_DONT_CARE, DontCare);
#undef AXDR_CHECK_TYPE

using axdr::DataType;
using axdr::DataValue;

// Максимум уровней в дереве: тот же предел, что у парсера и кодировщика.
constexpr size_t kMaxTreeHeight = axdr::kMaxDepth + 1;

// ---------- Ошибки ----------

thread_local std::string lastErrorMessage;

struct ApiFailure {
    int32_t code;
    const char* message;
};

[[noreturn]] void fail(int32_t code, const char* message) {
    throw ApiFailure{code, message};
}

void rememberError(const char* message) noexcept {
    try {
        lastErrorMessage = message;
    } catch (...) {
        // при нехватке памяти сообщение просто не сохраняется
    }
}

template <typename Action>
int32_t guarded(Action action) noexcept {
    try {
        action();
        return AXDR_OK;
    } catch (const ApiFailure& failure) {
        rememberError(failure.message);
        return failure.code;
    } catch (const axdr::ParseError& error) {
        rememberError(error.what());
        return AXDR_ERROR_PARSE;
    } catch (const axdr::EncodeError& error) {
        rememberError(error.what());
        return AXDR_ERROR_ENCODE;
    } catch (const std::bad_alloc&) {
        rememberError("Недостаточно памяти");
        return AXDR_ERROR_OUT_OF_MEMORY;
    } catch (const std::exception& error) {
        rememberError(error.what());
        return AXDR_ERROR_INTERNAL;
    } catch (...) {
        rememberError("Неизвестная внутренняя ошибка");
        return AXDR_ERROR_INTERNAL;
    }
}

// ---------- Доступ к значениям ----------

DataValue* asNative(AxdrValue* handle) { return reinterpret_cast<DataValue*>(handle); }
const DataValue* asNative(const AxdrValue* handle) {
    return reinterpret_cast<const DataValue*>(handle);
}
AxdrValue* toHandle(DataValue* value) { return reinterpret_cast<AxdrValue*>(value); }
const AxdrValue* toHandle(const DataValue* value) {
    return reinterpret_cast<const AxdrValue*>(value);
}

template <typename Pointer>
Pointer requireNotNull(Pointer pointer, const char* message) {
    if (pointer == nullptr) {
        fail(AXDR_ERROR_INVALID_ARGUMENT, message);
    }
    return pointer;
}

const DataValue& requireValue(const AxdrValue* handle) {
    return *requireNotNull(asNative(handle), "Нулевой указатель на значение");
}

DataValue& requireValue(AxdrValue* handle) {
    return *requireNotNull(asNative(handle), "Нулевой указатель на значение");
}

bool isContainerType(DataType type) {
    return type == DataType::Array || type == DataType::Structure ||
           type == DataType::CompactArray;
}

bool isKnownType(DataType type) {
    return isContainerType(type) || axdr::detail::isScalarType(type);
}

axdr::Scalar makeDefaultScalar(DataType type) {
    switch (type) {
        case DataType::Boolean: return false;
        case DataType::Integer:
        case DataType::Bcd: return static_cast<int8_t>(0);
        case DataType::Long: return static_cast<int16_t>(0);
        case DataType::DoubleLong: return static_cast<int32_t>(0);
        case DataType::Long64: return static_cast<int64_t>(0);
        case DataType::Unsigned:
        case DataType::Enum: return static_cast<uint8_t>(0);
        case DataType::LongUnsigned: return static_cast<uint16_t>(0);
        case DataType::DoubleLongUnsigned: return static_cast<uint32_t>(0);
        case DataType::Long64Unsigned: return static_cast<uint64_t>(0);
        case DataType::Float32: return 0.0f;
        case DataType::Float64: return 0.0;
        case DataType::OctetString: return std::vector<uint8_t>{};
        case DataType::VisibleString:
        case DataType::Utf8String: return std::string{};
        case DataType::BitString: return axdr::BitString{};
        case DataType::DateTime: return axdr::DateTime{};
        case DataType::Date: return axdr::Date{};
        case DataType::Time: return axdr::Time{};
        default: return std::monostate{};
    }
}

size_t heightOf(const DataValue& value) {
    size_t tallestChild = 0;
    for (const DataValue& child : value.children) {
        tallestChild = std::max(tallestChild, heightOf(child));
    }
    return tallestChild + 1;
}

void requireType(const DataValue& value, DataType expected, const char* message) {
    if (value.type != expected) {
        fail(AXDR_ERROR_TYPE_MISMATCH, message);
    }
}

void requireRange(bool inRange) {
    if (!inRange) {
        fail(AXDR_ERROR_VALUE_OUT_OF_RANGE, "Число не помещается в тип A-XDR");
    }
}

uint32_t checkedSize(size_t size) {
    if (size > std::numeric_limits<uint32_t>::max()) {
        fail(AXDR_ERROR_LIMIT_EXCEEDED, "Размер превышает 4 ГБ");
    }
    return static_cast<uint32_t>(size);
}

}  // namespace

extern "C" {

// ---------- Служебные ----------

AXDR_API uint32_t AXDR_CALL axdr_get_version(void) {
    return (AXDR_VERSION_MAJOR << 16) | (AXDR_VERSION_MINOR << 8) | AXDR_VERSION_PATCH;
}

AXDR_API uint32_t AXDR_CALL axdr_get_last_error(char* buffer, uint32_t capacity) {
    const std::string& message = lastErrorMessage;
    if (buffer != nullptr && capacity > 0) {
        const size_t copyCount = std::min<size_t>(message.size(), capacity - 1);
        std::memcpy(buffer, message.data(), copyCount);
        buffer[copyCount] = '\0';
    }
    return static_cast<uint32_t>(message.size());
}

// ---------- Разбор и кодирование ----------

AXDR_API int32_t AXDR_CALL axdr_parse(const uint8_t* data, uint32_t size, AxdrValue** outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        *outValue = nullptr;
        if (data == nullptr && size > 0) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "data равен NULL при ненулевом размере");
        }
        std::vector<uint8_t> bytes;
        if (size > 0) {
            bytes.assign(data, data + size);
        }
        std::unique_ptr<DataValue> value(new DataValue(axdr::parse(bytes)));
        *outValue = toHandle(value.release());
    });
}

AXDR_API int32_t AXDR_CALL axdr_encode(const AxdrValue* value, AxdrBuffer** outBuffer) {
    return guarded([&] {
        requireNotNull(outBuffer, "outBuffer не может быть NULL");
        *outBuffer = nullptr;
        const DataValue& source = requireValue(value);
        std::unique_ptr<AxdrBuffer> buffer(new AxdrBuffer());
        buffer->bytes = axdr::encode(source);
        checkedSize(buffer->bytes.size());
        *outBuffer = buffer.release();
    });
}

AXDR_API const uint8_t* AXDR_CALL axdr_buffer_data(const AxdrBuffer* buffer) {
    return buffer == nullptr ? nullptr : buffer->bytes.data();
}

AXDR_API uint32_t AXDR_CALL axdr_buffer_size(const AxdrBuffer* buffer) {
    return buffer == nullptr ? 0 : static_cast<uint32_t>(buffer->bytes.size());
}

AXDR_API void AXDR_CALL axdr_buffer_free(AxdrBuffer* buffer) {
    delete buffer;
}

AXDR_API void AXDR_CALL axdr_value_free(AxdrValue* value) {
    delete asNative(value);
}

// ---------- Чтение ----------

AXDR_API int32_t AXDR_CALL axdr_value_get_type(const AxdrValue* value, int32_t* outType) {
    return guarded([&] {
        requireNotNull(outType, "outType не может быть NULL");
        *outType = static_cast<int32_t>(requireValue(value).type);
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_child_count(const AxdrValue* value,
                                                      uint32_t* outCount) {
    return guarded([&] {
        requireNotNull(outCount, "outCount не может быть NULL");
        const DataValue& source = requireValue(value);
        if (!isContainerType(source.type)) {
            fail(AXDR_ERROR_TYPE_MISMATCH, "У значения нет дочерних элементов");
        }
        *outCount = checkedSize(source.children.size());
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_child(const AxdrValue* value, uint32_t index,
                                                const AxdrValue** outChild) {
    return guarded([&] {
        requireNotNull(outChild, "outChild не может быть NULL");
        *outChild = nullptr;
        const DataValue& source = requireValue(value);
        if (!isContainerType(source.type)) {
            fail(AXDR_ERROR_TYPE_MISMATCH, "У значения нет дочерних элементов");
        }
        if (index >= source.children.size()) {
            fail(AXDR_ERROR_INDEX_OUT_OF_RANGE, "Индекс дочернего элемента вне диапазона");
        }
        *outChild = toHandle(&source.children[index]);
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_bool(const AxdrValue* value, int32_t* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        requireType(source, DataType::Boolean, "Значение не boolean");
        *outValue = std::get<bool>(source.scalar) ? 1 : 0;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_int64(const AxdrValue* value, int64_t* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        switch (source.type) {
            case DataType::Integer:
            case DataType::Bcd: *outValue = std::get<int8_t>(source.scalar); break;
            case DataType::Long: *outValue = std::get<int16_t>(source.scalar); break;
            case DataType::DoubleLong: *outValue = std::get<int32_t>(source.scalar); break;
            case DataType::Long64: *outValue = std::get<int64_t>(source.scalar); break;
            default: fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является знаковым целым");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_uint64(const AxdrValue* value, uint64_t* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        switch (source.type) {
            case DataType::Unsigned:
            case DataType::Enum: *outValue = std::get<uint8_t>(source.scalar); break;
            case DataType::LongUnsigned: *outValue = std::get<uint16_t>(source.scalar); break;
            case DataType::DoubleLongUnsigned: *outValue = std::get<uint32_t>(source.scalar); break;
            case DataType::Long64Unsigned: *outValue = std::get<uint64_t>(source.scalar); break;
            default: fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является беззнаковым целым");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_double(const AxdrValue* value, double* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        if (source.type == DataType::Float32) {
            *outValue = std::get<float>(source.scalar);
        } else if (source.type == DataType::Float64) {
            *outValue = std::get<double>(source.scalar);
        } else {
            fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является числом с плавающей точкой");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_bytes(const AxdrValue* value, const uint8_t** outData,
                                                uint32_t* outSize) {
    return guarded([&] {
        requireNotNull(outData, "outData не может быть NULL");
        requireNotNull(outSize, "outSize не может быть NULL");
        *outData = nullptr;
        *outSize = 0;
        const DataValue& source = requireValue(value);
        if (source.type == DataType::OctetString) {
            const std::vector<uint8_t>& bytes = std::get<std::vector<uint8_t>>(source.scalar);
            *outSize = checkedSize(bytes.size());
            *outData = bytes.data();
        } else if (source.type == DataType::VisibleString ||
                   source.type == DataType::Utf8String) {
            const std::string& text = std::get<std::string>(source.scalar);
            *outSize = checkedSize(text.size());
            *outData = reinterpret_cast<const uint8_t*>(text.data());
        } else {
            fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является строкой байт");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_bit_string(const AxdrValue* value,
                                                     const uint8_t** outData,
                                                     uint32_t* outByteCount,
                                                     uint32_t* outBitCount) {
    return guarded([&] {
        requireNotNull(outData, "outData не может быть NULL");
        requireNotNull(outByteCount, "outByteCount не может быть NULL");
        requireNotNull(outBitCount, "outBitCount не может быть NULL");
        *outData = nullptr;
        *outByteCount = 0;
        *outBitCount = 0;
        const DataValue& source = requireValue(value);
        requireType(source, DataType::BitString, "Значение не bit-string");
        const axdr::BitString& bits = std::get<axdr::BitString>(source.scalar);
        *outByteCount = checkedSize(bits.bytes.size());
        *outBitCount = checkedSize(bits.bitCount);
        *outData = bits.bytes.data();
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_date_time(const AxdrValue* value,
                                                    AxdrDateTime* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        requireType(source, DataType::DateTime, "Значение не date-time");
        const axdr::DateTime& stamp = std::get<axdr::DateTime>(source.scalar);
        outValue->year = stamp.year;
        outValue->month = stamp.month;
        outValue->dayOfMonth = stamp.dayOfMonth;
        outValue->dayOfWeek = stamp.dayOfWeek;
        outValue->hour = stamp.hour;
        outValue->minute = stamp.minute;
        outValue->second = stamp.second;
        outValue->hundredths = stamp.hundredths;
        outValue->deviation = stamp.deviation;
        outValue->clockStatus = stamp.clockStatus;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_date(const AxdrValue* value, AxdrDate* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        requireType(source, DataType::Date, "Значение не date");
        const axdr::Date& date = std::get<axdr::Date>(source.scalar);
        outValue->year = date.year;
        outValue->month = date.month;
        outValue->dayOfMonth = date.dayOfMonth;
        outValue->dayOfWeek = date.dayOfWeek;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_time(const AxdrValue* value, AxdrTime* outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        const DataValue& source = requireValue(value);
        requireType(source, DataType::Time, "Значение не time");
        const axdr::Time& time = std::get<axdr::Time>(source.scalar);
        outValue->hour = time.hour;
        outValue->minute = time.minute;
        outValue->second = time.second;
        outValue->hundredths = time.hundredths;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_get_compact_description(const AxdrValue* value,
                                                              AxdrBuffer** outBuffer) {
    return guarded([&] {
        requireNotNull(outBuffer, "outBuffer не может быть NULL");
        *outBuffer = nullptr;
        const DataValue& source = requireValue(value);
        requireType(source, DataType::CompactArray, "Значение не compact-array");
        if (!source.compactDescription.has_value()) {
            return;
        }
        std::unique_ptr<AxdrBuffer> buffer(new AxdrBuffer());
        axdr::encode_detail::writeTypeDescription(buffer->bytes, *source.compactDescription, 1);
        *outBuffer = buffer.release();
    });
}

// ---------- Создание и изменение ----------

AXDR_API int32_t AXDR_CALL axdr_value_create(int32_t type, AxdrValue** outValue) {
    return guarded([&] {
        requireNotNull(outValue, "outValue не может быть NULL");
        *outValue = nullptr;
        if (type < 0 || type > 255) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "Неизвестный тег типа");
        }
        const DataType dataType = static_cast<DataType>(type);
        if (!isKnownType(dataType)) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "Неизвестный тег типа");
        }
        std::unique_ptr<DataValue> value(new DataValue());
        value->type = dataType;
        value->scalar = makeDefaultScalar(dataType);
        *outValue = toHandle(value.release());
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_add_child(AxdrValue* parent, AxdrValue* child) {
    if (parent != nullptr && parent == child) {
        rememberError("Нельзя добавить значение в само себя");
        return AXDR_ERROR_INVALID_ARGUMENT;  // владение не передано, освобождать нечего
    }
    // Владение child переходит сюда при любом исходе.
    std::unique_ptr<DataValue> owned(asNative(child));
    return guarded([&] {
        DataValue& target = requireValue(parent);
        requireNotNull(owned.get(), "child не может быть NULL");
        if (!isContainerType(target.type)) {
            fail(AXDR_ERROR_TYPE_MISMATCH, "Дочерние элементы можно добавлять только в контейнер");
        }
        if (heightOf(*owned) + 1 > kMaxTreeHeight) {
            fail(AXDR_ERROR_LIMIT_EXCEEDED, "Превышена допустимая вложенность");
        }
        target.children.push_back(std::move(*owned));
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_bool(AxdrValue* value, int32_t newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        requireType(target, DataType::Boolean, "Значение не boolean");
        target.scalar = (newValue != 0);
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_int64(AxdrValue* value, int64_t newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        switch (target.type) {
            case DataType::Integer:
            case DataType::Bcd:
                requireRange(newValue >= INT8_MIN && newValue <= INT8_MAX);
                target.scalar = static_cast<int8_t>(newValue);
                break;
            case DataType::Long:
                requireRange(newValue >= INT16_MIN && newValue <= INT16_MAX);
                target.scalar = static_cast<int16_t>(newValue);
                break;
            case DataType::DoubleLong:
                requireRange(newValue >= INT32_MIN && newValue <= INT32_MAX);
                target.scalar = static_cast<int32_t>(newValue);
                break;
            case DataType::Long64:
                target.scalar = newValue;
                break;
            default:
                fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является знаковым целым");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_uint64(AxdrValue* value, uint64_t newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        switch (target.type) {
            case DataType::Unsigned:
            case DataType::Enum:
                requireRange(newValue <= UINT8_MAX);
                target.scalar = static_cast<uint8_t>(newValue);
                break;
            case DataType::LongUnsigned:
                requireRange(newValue <= UINT16_MAX);
                target.scalar = static_cast<uint16_t>(newValue);
                break;
            case DataType::DoubleLongUnsigned:
                requireRange(newValue <= UINT32_MAX);
                target.scalar = static_cast<uint32_t>(newValue);
                break;
            case DataType::Long64Unsigned:
                target.scalar = newValue;
                break;
            default:
                fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является беззнаковым целым");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_double(AxdrValue* value, double newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        if (target.type == DataType::Float32) {
            // Преобразование double -> float за пределами диапазона не определено стандартом.
            requireRange(!std::isfinite(newValue) || std::fabs(newValue) <= FLT_MAX);
            target.scalar = static_cast<float>(newValue);
        } else if (target.type == DataType::Float64) {
            target.scalar = newValue;
        } else {
            fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является числом с плавающей точкой");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_bytes(AxdrValue* value, const uint8_t* data,
                                                uint32_t size) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        if (data == nullptr && size > 0) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "data равен NULL при ненулевом размере");
        }
        if (target.type == DataType::OctetString) {
            target.scalar = std::vector<uint8_t>(data, data + size);
        } else if (target.type == DataType::VisibleString ||
                   target.type == DataType::Utf8String) {
            target.scalar = std::string(reinterpret_cast<const char*>(data), size);
        } else {
            fail(AXDR_ERROR_TYPE_MISMATCH, "Значение не является строкой байт");
        }
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_bit_string(AxdrValue* value, const uint8_t* data,
                                                     uint32_t byteCount, uint32_t bitCount) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        requireType(target, DataType::BitString, "Значение не bit-string");
        if (data == nullptr && byteCount > 0) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "data равен NULL при ненулевом размере");
        }
        if (static_cast<uint64_t>(byteCount) != (static_cast<uint64_t>(bitCount) + 7) / 8) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "Размер bit-string не соответствует числу бит");
        }
        axdr::BitString bits;
        bits.bitCount = bitCount;
        bits.bytes.assign(data, data + byteCount);
        target.scalar = std::move(bits);
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_date_time(AxdrValue* value,
                                                    const AxdrDateTime* newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        requireType(target, DataType::DateTime, "Значение не date-time");
        requireNotNull(newValue, "newValue не может быть NULL");
        axdr::DateTime stamp;
        stamp.year = newValue->year;
        stamp.month = newValue->month;
        stamp.dayOfMonth = newValue->dayOfMonth;
        stamp.dayOfWeek = newValue->dayOfWeek;
        stamp.hour = newValue->hour;
        stamp.minute = newValue->minute;
        stamp.second = newValue->second;
        stamp.hundredths = newValue->hundredths;
        stamp.deviation = newValue->deviation;
        stamp.clockStatus = newValue->clockStatus;
        target.scalar = stamp;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_date(AxdrValue* value, const AxdrDate* newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        requireType(target, DataType::Date, "Значение не date");
        requireNotNull(newValue, "newValue не может быть NULL");
        axdr::Date date;
        date.year = newValue->year;
        date.month = newValue->month;
        date.dayOfMonth = newValue->dayOfMonth;
        date.dayOfWeek = newValue->dayOfWeek;
        target.scalar = date;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_time(AxdrValue* value, const AxdrTime* newValue) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        requireType(target, DataType::Time, "Значение не time");
        requireNotNull(newValue, "newValue не может быть NULL");
        axdr::Time time;
        time.hour = newValue->hour;
        time.minute = newValue->minute;
        time.second = newValue->second;
        time.hundredths = newValue->hundredths;
        target.scalar = time;
    });
}

AXDR_API int32_t AXDR_CALL axdr_value_set_compact_description(AxdrValue* value,
                                                              const uint8_t* data,
                                                              uint32_t size) {
    return guarded([&] {
        DataValue& target = requireValue(value);
        requireType(target, DataType::CompactArray, "Значение не compact-array");
        if (data == nullptr) {
            fail(AXDR_ERROR_INVALID_ARGUMENT, "data не может быть NULL");
        }
        axdr::ByteReader reader(data, size);
        axdr::TypeDescription description = axdr::detail::parseTypeDescription(reader, 1);
        if (reader.remaining() != 0) {
            fail(AXDR_ERROR_PARSE, "После описания типа остались лишние байты");
        }
        target.compactDescription = std::move(description);
    });
}

}  // extern "C"
