#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "axdr_c_api.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

// ---------- RAII-обёртки и помощники ----------

struct ValueDeleter {
    void operator()(AxdrValue* value) const { axdr_value_free(value); }
};
struct BufferDeleter {
    void operator()(AxdrBuffer* buffer) const { axdr_buffer_free(buffer); }
};
using ValuePtr = std::unique_ptr<AxdrValue, ValueDeleter>;
using BufferPtr = std::unique_ptr<AxdrBuffer, BufferDeleter>;

std::vector<uint8_t> hexToBytes(const std::string& text) {
    std::vector<uint8_t> bytes;
    std::string digits;
    for (char symbol : text) {
        if (std::isxdigit(static_cast<unsigned char>(symbol))) {
            digits.push_back(symbol);
        }
    }
    for (size_t position = 0; position + 1 < digits.size(); position += 2) {
        bytes.push_back(static_cast<uint8_t>(std::stoi(digits.substr(position, 2), nullptr, 16)));
    }
    return bytes;
}

std::string bufferToHex(const AxdrBuffer* buffer) {
    static const char* const digits = "0123456789ABCDEF";
    std::string result;
    const uint8_t* data = axdr_buffer_data(buffer);
    for (uint32_t index = 0; index < axdr_buffer_size(buffer); ++index) {
        result.push_back(digits[data[index] >> 4]);
        result.push_back(digits[data[index] & 0x0F]);
    }
    return result;
}

std::string lastError() {
    std::vector<char> buffer(1024);
    const uint32_t length = axdr_get_last_error(buffer.data(), static_cast<uint32_t>(buffer.size()));
    return std::string(buffer.data(), std::min<size_t>(length, buffer.size() - 1));
}

ValuePtr parseHex(const std::string& text) {
    const std::vector<uint8_t> bytes = hexToBytes(text);
    AxdrValue* raw = nullptr;
    const int32_t result = axdr_parse(bytes.data(), static_cast<uint32_t>(bytes.size()), &raw);
    EXPECT_EQ(result, AXDR_OK) << text << ": " << lastError();
    return ValuePtr(raw);
}

ValuePtr createValue(int32_t type) {
    AxdrValue* raw = nullptr;
    EXPECT_EQ(axdr_value_create(type, &raw), AXDR_OK) << lastError();
    return ValuePtr(raw);
}

std::string encodeToHex(const AxdrValue* value) {
    AxdrBuffer* raw = nullptr;
    EXPECT_EQ(axdr_encode(value, &raw), AXDR_OK) << lastError();
    BufferPtr buffer(raw);
    return buffer ? bufferToHex(buffer.get()) : std::string();
}

const AxdrValue* childAt(const AxdrValue* parent, uint32_t index) {
    const AxdrValue* child = nullptr;
    EXPECT_EQ(axdr_value_get_child(parent, index, &child), AXDR_OK) << lastError();
    return child;
}

int32_t typeOf(const AxdrValue* value) {
    int32_t type = -1;
    EXPECT_EQ(axdr_value_get_type(value, &type), AXDR_OK);
    return type;
}

// n контейнеров-массивов друг в друге, внутри — null-data. Владение уходит в axdr_value_add_child.
// Возвращает результат последнего add_child (первая неудача прекращает построение).
int32_t buildNestedArrays(size_t levels, ValuePtr& outRoot) {
    ValuePtr current = createValue(AXDR_TYPE_NULL_DATA);
    for (size_t level = 0; level < levels; ++level) {
        ValuePtr container = createValue(AXDR_TYPE_ARRAY);
        const int32_t result = axdr_value_add_child(container.get(), current.release());
        if (result != AXDR_OK) {
            return result;
        }
        current = std::move(container);
    }
    outRoot = std::move(current);
    return AXDR_OK;
}

// ---------- Служебные ----------

TEST(CApiBasics, VersionMatchesHeader) {
    EXPECT_EQ(axdr_get_version(), (AXDR_VERSION_MAJOR << 16) | (AXDR_VERSION_MINOR << 8) |
                                      AXDR_VERSION_PATCH);
}

TEST(CApiBasics, FreeFunctionsAcceptNull) {
    axdr_value_free(nullptr);
    axdr_buffer_free(nullptr);
    EXPECT_EQ(axdr_buffer_size(nullptr), 0u);
    EXPECT_EQ(axdr_buffer_data(nullptr), nullptr);
}

TEST(CApiBasics, LastErrorTruncationReportsFullLength) {
    const uint8_t bad[] = {0x63};
    AxdrValue* value = nullptr;
    ASSERT_EQ(axdr_parse(bad, 1, &value), AXDR_ERROR_PARSE);
    const uint32_t fullLength = axdr_get_last_error(nullptr, 0);
    EXPECT_GT(fullLength, 4u);

    char small[5];
    EXPECT_EQ(axdr_get_last_error(small, sizeof(small)), fullLength);
    EXPECT_EQ(small[4], '\0');  // всегда завершён нулём
}

// ---------- Разбор и чтение ----------

TEST(CApiRead, DemoStructureTraversalAndRoundTrip) {
    const std::string text = "02 04 12 00 0A 09 03 41 42 43 11 05 01 02 10 FF FE 10 01 2C";
    ValuePtr root = parseHex(text);
    ASSERT_TRUE(root);
    EXPECT_EQ(typeOf(root.get()), AXDR_TYPE_STRUCTURE);

    uint32_t count = 0;
    ASSERT_EQ(axdr_value_get_child_count(root.get(), &count), AXDR_OK);
    ASSERT_EQ(count, 4u);

    uint64_t unsignedValue = 0;
    ASSERT_EQ(axdr_value_get_uint64(childAt(root.get(), 0), &unsignedValue), AXDR_OK);
    EXPECT_EQ(unsignedValue, 10u);

    const uint8_t* data = nullptr;
    uint32_t size = 0;
    ASSERT_EQ(axdr_value_get_bytes(childAt(root.get(), 1), &data, &size), AXDR_OK);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(data), size), "ABC");

    const AxdrValue* innerArray = childAt(root.get(), 3);
    EXPECT_EQ(typeOf(innerArray), AXDR_TYPE_ARRAY);
    int64_t signedValue = 0;
    ASSERT_EQ(axdr_value_get_int64(childAt(innerArray, 0), &signedValue), AXDR_OK);
    EXPECT_EQ(signedValue, -2);
    ASSERT_EQ(axdr_value_get_int64(childAt(innerArray, 1), &signedValue), AXDR_OK);
    EXPECT_EQ(signedValue, 300);

    EXPECT_EQ(encodeToHex(root.get()), "020412000A09034142431105010210FFFE10012C");
}

TEST(CApiRead, SignedAndUnsignedAndBooleanScalars) {
    int64_t signedValue = 0;
    uint64_t unsignedValue = 0;
    int32_t boolValue = -1;

    ValuePtr minimum = parseHex("05 80 00 00 00");
    ASSERT_EQ(axdr_value_get_int64(minimum.get(), &signedValue), AXDR_OK);
    EXPECT_EQ(signedValue, INT32_MIN);

    ValuePtr minimum64 = parseHex("14 80 00 00 00 00 00 00 00");
    ASSERT_EQ(axdr_value_get_int64(minimum64.get(), &signedValue), AXDR_OK);
    EXPECT_EQ(signedValue, INT64_MIN);

    ValuePtr maximum64 = parseHex("15 FF FF FF FF FF FF FF FF");
    ASSERT_EQ(axdr_value_get_uint64(maximum64.get(), &unsignedValue), AXDR_OK);
    EXPECT_EQ(unsignedValue, UINT64_MAX);

    ValuePtr enumeration = parseHex("16 07");
    ASSERT_EQ(axdr_value_get_uint64(enumeration.get(), &unsignedValue), AXDR_OK);
    EXPECT_EQ(unsignedValue, 7u);

    ValuePtr boolean = parseHex("03 01");
    ASSERT_EQ(axdr_value_get_bool(boolean.get(), &boolValue), AXDR_OK);
    EXPECT_EQ(boolValue, 1);
}

TEST(CApiRead, FloatingPoint) {
    double number = 0;
    ValuePtr single = parseHex("17 40 49 0F DB");
    ASSERT_EQ(axdr_value_get_double(single.get(), &number), AXDR_OK);
    EXPECT_FLOAT_EQ(static_cast<float>(number), 3.14159274f);

    ValuePtr twin = parseHex("18 40 09 21 FB 54 44 2D 18");
    ASSERT_EQ(axdr_value_get_double(twin.get(), &number), AXDR_OK);
    EXPECT_DOUBLE_EQ(number, 3.141592653589793);
}

TEST(CApiRead, StringsAndEmptyStrings) {
    const uint8_t* data = nullptr;
    uint32_t size = 99;
    ValuePtr visible = parseHex("0A 03 61 62 63");
    ASSERT_EQ(axdr_value_get_bytes(visible.get(), &data, &size), AXDR_OK);
    EXPECT_EQ(size, 3u);

    ValuePtr empty = parseHex("09 00");
    ASSERT_EQ(axdr_value_get_bytes(empty.get(), &data, &size), AXDR_OK);
    EXPECT_EQ(size, 0u);

    ValuePtr utf8 = parseHex("0C 02 D0 96");
    ASSERT_EQ(axdr_value_get_bytes(utf8.get(), &data, &size), AXDR_OK);
    ASSERT_EQ(size, 2u);
    EXPECT_EQ(data[0], 0xD0);
    EXPECT_EQ(data[1], 0x96);
}

TEST(CApiRead, BitString) {
    ValuePtr bits = parseHex("04 0B FF A0");
    const uint8_t* data = nullptr;
    uint32_t byteCount = 0;
    uint32_t bitCount = 0;
    ASSERT_EQ(axdr_value_get_bit_string(bits.get(), &data, &byteCount, &bitCount), AXDR_OK);
    EXPECT_EQ(bitCount, 11u);
    ASSERT_EQ(byteCount, 2u);
    EXPECT_EQ(data[0], 0xFF);
    EXPECT_EQ(data[1], 0xA0);
}

TEST(CApiRead, DateTimeDateAndTime) {
    ValuePtr stamp = parseHex("19 07 E9 0C 08 02 0A 1E 05 32 FF C4 01");
    AxdrDateTime dateTime{};
    ASSERT_EQ(axdr_value_get_date_time(stamp.get(), &dateTime), AXDR_OK);
    EXPECT_EQ(+dateTime.year, 2025);
    EXPECT_EQ(+dateTime.month, 12);
    EXPECT_EQ(+dateTime.dayOfMonth, 8);
    EXPECT_EQ(+dateTime.dayOfWeek, 2);
    EXPECT_EQ(+dateTime.hour, 10);
    EXPECT_EQ(+dateTime.minute, 30);
    EXPECT_EQ(+dateTime.second, 5);
    EXPECT_EQ(+dateTime.hundredths, 50);
    EXPECT_EQ(+dateTime.deviation, -60);
    EXPECT_EQ(+dateTime.clockStatus, 1);

    ValuePtr dateValue = parseHex("1A 07 E9 0C 08 02");
    AxdrDate date{};
    ASSERT_EQ(axdr_value_get_date(dateValue.get(), &date), AXDR_OK);
    EXPECT_EQ(+date.year, 2025);
    EXPECT_EQ(+date.dayOfWeek, 2);

    ValuePtr timeValue = parseHex("1B 0A 1E 05 32");
    AxdrTime time{};
    ASSERT_EQ(axdr_value_get_time(timeValue.get(), &time), AXDR_OK);
    EXPECT_EQ(+time.hour, 10);
    EXPECT_EQ(+time.hundredths, 50);
}

TEST(CApiRead, GettersRejectWrongTypes) {
    ValuePtr unsignedValue = parseHex("11 05");
    int64_t signedValue = 0;
    int32_t boolValue = 0;
    double number = 0;
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    uint32_t count = 0;
    AxdrDateTime dateTime{};
    EXPECT_EQ(axdr_value_get_int64(unsignedValue.get(), &signedValue), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_get_bool(unsignedValue.get(), &boolValue), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_get_double(unsignedValue.get(), &number), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_get_bytes(unsignedValue.get(), &data, &size), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_get_child_count(unsignedValue.get(), &count), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_get_date_time(unsignedValue.get(), &dateTime), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_FALSE(lastError().empty());
}

TEST(CApiRead, ChildIndexOutOfRange) {
    ValuePtr array = parseHex("01 02 11 01 11 02");
    const AxdrValue* child = reinterpret_cast<const AxdrValue*>(0x1);
    EXPECT_EQ(axdr_value_get_child(array.get(), 2, &child), AXDR_ERROR_INDEX_OUT_OF_RANGE);
    EXPECT_EQ(child, nullptr);
}

TEST(CApiRead, NullArgumentsAreRejected) {
    int32_t type = 0;
    EXPECT_EQ(axdr_value_get_type(nullptr, &type), AXDR_ERROR_INVALID_ARGUMENT);
    ValuePtr value = parseHex("11 05");
    EXPECT_EQ(axdr_value_get_type(value.get(), nullptr), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_parse(nullptr, 0, nullptr), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_encode(nullptr, nullptr), AXDR_ERROR_INVALID_ARGUMENT);
    AxdrBuffer* buffer = reinterpret_cast<AxdrBuffer*>(0x1);
    EXPECT_EQ(axdr_encode(nullptr, &buffer), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(buffer, nullptr);
}

// ---------- Некорректные данные ----------

TEST(CApiParseErrors, ReturnsParseErrorAndNullOutput) {
    const std::vector<std::string> badInputs = {
        "", "63", "09 05 41 42", "11 05 00", "01 05 11 01", "09 80", "13 13 00", "13 12 03 00 01 00",
    };
    for (const std::string& text : badInputs) {
        const std::vector<uint8_t> bytes = hexToBytes(text);
        AxdrValue* value = reinterpret_cast<AxdrValue*>(0x1);
        EXPECT_EQ(axdr_parse(bytes.empty() ? nullptr : bytes.data(),
                             static_cast<uint32_t>(bytes.size()), &value),
                  AXDR_ERROR_PARSE) << "hex: " << text;
        EXPECT_EQ(value, nullptr) << "hex: " << text;
        EXPECT_FALSE(lastError().empty());
    }
}

TEST(CApiParseErrors, NullDataWithNonZeroSizeIsInvalidArgument) {
    AxdrValue* value = nullptr;
    EXPECT_EQ(axdr_parse(nullptr, 5, &value), AXDR_ERROR_INVALID_ARGUMENT);
}

TEST(CApiParseErrors, NestingTooDeep) {
    std::string text;
    for (int level = 0; level < 33; ++level) {
        text += "01 01 ";
    }
    text += "00";
    const std::vector<uint8_t> bytes = hexToBytes(text);
    AxdrValue* value = nullptr;
    EXPECT_EQ(axdr_parse(bytes.data(), static_cast<uint32_t>(bytes.size()), &value),
              AXDR_ERROR_PARSE);
}

// ---------- Построение и кодирование ----------

TEST(CApiBuild, BuildsDemoStructure) {
    ValuePtr root = createValue(AXDR_TYPE_STRUCTURE);

    ValuePtr first = createValue(AXDR_TYPE_LONG_UNSIGNED);
    ASSERT_EQ(axdr_value_set_uint64(first.get(), 10), AXDR_OK);
    ASSERT_EQ(axdr_value_add_child(root.get(), first.release()), AXDR_OK);

    ValuePtr second = createValue(AXDR_TYPE_OCTET_STRING);
    const uint8_t text[] = {0x41, 0x42, 0x43};
    ASSERT_EQ(axdr_value_set_bytes(second.get(), text, 3), AXDR_OK);
    ASSERT_EQ(axdr_value_add_child(root.get(), second.release()), AXDR_OK);

    ValuePtr third = createValue(AXDR_TYPE_UNSIGNED);
    ASSERT_EQ(axdr_value_set_uint64(third.get(), 5), AXDR_OK);
    ASSERT_EQ(axdr_value_add_child(root.get(), third.release()), AXDR_OK);

    ValuePtr array = createValue(AXDR_TYPE_ARRAY);
    for (int64_t number : {int64_t{-2}, int64_t{300}}) {
        ValuePtr element = createValue(AXDR_TYPE_LONG);
        ASSERT_EQ(axdr_value_set_int64(element.get(), number), AXDR_OK);
        ASSERT_EQ(axdr_value_add_child(array.get(), element.release()), AXDR_OK);
    }
    ASSERT_EQ(axdr_value_add_child(root.get(), array.release()), AXDR_OK);

    EXPECT_EQ(encodeToHex(root.get()), "020412000A09034142431105010210FFFE10012C");
}

TEST(CApiBuild, DefaultValuesEncode) {
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_NULL_DATA).get()), "00");
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_BOOLEAN).get()), "0300");
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_LONG).get()), "100000");
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_OCTET_STRING).get()), "0900");
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_BIT_STRING).get()), "0400");
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_ARRAY).get()), "0100");
    EXPECT_EQ(encodeToHex(createValue(AXDR_TYPE_FLOAT32).get()), "1700000000");
}

TEST(CApiBuild, SetEveryScalarKindAndRoundTrip) {
    ValuePtr structure = createValue(AXDR_TYPE_STRUCTURE);

    auto addScalar = [&](ValuePtr value) {
        ASSERT_EQ(axdr_value_add_child(structure.get(), value.release()), AXDR_OK);
    };

    ValuePtr boolean = createValue(AXDR_TYPE_BOOLEAN);
    ASSERT_EQ(axdr_value_set_bool(boolean.get(), 1), AXDR_OK);
    addScalar(std::move(boolean));

    ValuePtr minimum = createValue(AXDR_TYPE_LONG64);
    ASSERT_EQ(axdr_value_set_int64(minimum.get(), INT64_MIN), AXDR_OK);
    addScalar(std::move(minimum));

    ValuePtr single = createValue(AXDR_TYPE_FLOAT32);
    ASSERT_EQ(axdr_value_set_double(single.get(), 3.14159274f), AXDR_OK);
    addScalar(std::move(single));

    ValuePtr twin = createValue(AXDR_TYPE_FLOAT64);
    ASSERT_EQ(axdr_value_set_double(twin.get(), 3.141592653589793), AXDR_OK);
    addScalar(std::move(twin));

    ValuePtr text = createValue(AXDR_TYPE_VISIBLE_STRING);
    const uint8_t letters[] = {'a', 'b', 'c'};
    ASSERT_EQ(axdr_value_set_bytes(text.get(), letters, 3), AXDR_OK);
    addScalar(std::move(text));

    ValuePtr bits = createValue(AXDR_TYPE_BIT_STRING);
    const uint8_t bitBytes[] = {0xFF, 0xA0};
    ASSERT_EQ(axdr_value_set_bit_string(bits.get(), bitBytes, 2, 11), AXDR_OK);
    addScalar(std::move(bits));

    ValuePtr stamp = createValue(AXDR_TYPE_DATE_TIME);
    AxdrDateTime dateTime{2025, 12, 8, 2, 10, 30, 0, 0, -60, 0};
    ASSERT_EQ(axdr_value_set_date_time(stamp.get(), &dateTime), AXDR_OK);
    addScalar(std::move(stamp));

    ValuePtr date = createValue(AXDR_TYPE_DATE);
    AxdrDate dateRecord{2025, 12, 8, 2};
    ASSERT_EQ(axdr_value_set_date(date.get(), &dateRecord), AXDR_OK);
    addScalar(std::move(date));

    ValuePtr time = createValue(AXDR_TYPE_TIME);
    AxdrTime timeRecord{10, 30, 0, 0};
    ASSERT_EQ(axdr_value_set_time(time.get(), &timeRecord), AXDR_OK);
    addScalar(std::move(time));

    const std::string encoded = encodeToHex(structure.get());
    EXPECT_EQ(encoded,
              "0209"
              "0301"
              "148000000000000000"
              "17" "40490FDB"
              "18" "400921FB54442D18"
              "0A03616263"
              "040BFFA0"
              "1907E90C08020A1E0000FFC400"
              "1A07E90C0802"
              "1B0A1E0000");

    // Результат читается обратно и кодируется в те же байты.
    ValuePtr reparsed = parseHex(encoded);
    ASSERT_TRUE(reparsed);
    EXPECT_EQ(encodeToHex(reparsed.get()), encoded);
}

TEST(CApiBuild, RangeChecksOnIntegerSetters) {
    ValuePtr integer = createValue(AXDR_TYPE_INTEGER);
    EXPECT_EQ(axdr_value_set_int64(integer.get(), 127), AXDR_OK);
    EXPECT_EQ(axdr_value_set_int64(integer.get(), 128), AXDR_ERROR_VALUE_OUT_OF_RANGE);
    EXPECT_EQ(axdr_value_set_int64(integer.get(), -129), AXDR_ERROR_VALUE_OUT_OF_RANGE);

    ValuePtr shortValue = createValue(AXDR_TYPE_LONG);
    EXPECT_EQ(axdr_value_set_int64(shortValue.get(), 32768), AXDR_ERROR_VALUE_OUT_OF_RANGE);

    ValuePtr doubleLong = createValue(AXDR_TYPE_DOUBLE_LONG);
    EXPECT_EQ(axdr_value_set_int64(doubleLong.get(), int64_t{INT32_MAX} + 1),
              AXDR_ERROR_VALUE_OUT_OF_RANGE);

    ValuePtr byteValue = createValue(AXDR_TYPE_UNSIGNED);
    EXPECT_EQ(axdr_value_set_uint64(byteValue.get(), 255), AXDR_OK);
    EXPECT_EQ(axdr_value_set_uint64(byteValue.get(), 256), AXDR_ERROR_VALUE_OUT_OF_RANGE);

    ValuePtr longUnsigned = createValue(AXDR_TYPE_LONG_UNSIGNED);
    EXPECT_EQ(axdr_value_set_uint64(longUnsigned.get(), 65536), AXDR_ERROR_VALUE_OUT_OF_RANGE);

    ValuePtr doubleLongUnsigned = createValue(AXDR_TYPE_DOUBLE_LONG_UNSIGNED);
    EXPECT_EQ(axdr_value_set_uint64(doubleLongUnsigned.get(), uint64_t{UINT32_MAX} + 1),
              AXDR_ERROR_VALUE_OUT_OF_RANGE);

    // неудачная запись не меняет значение
    int64_t stored = 0;
    ASSERT_EQ(axdr_value_get_int64(integer.get(), &stored), AXDR_OK);
    EXPECT_EQ(stored, 127);
}

TEST(CApiBuild, Float32OverflowIsRejectedButSpecialValuesAreAllowed) {
    ValuePtr single = createValue(AXDR_TYPE_FLOAT32);
    EXPECT_EQ(axdr_value_set_double(single.get(), 1e300), AXDR_ERROR_VALUE_OUT_OF_RANGE);
    EXPECT_EQ(axdr_value_set_double(single.get(), -1e300), AXDR_ERROR_VALUE_OUT_OF_RANGE);
    EXPECT_EQ(axdr_value_set_double(single.get(), std::numeric_limits<double>::infinity()), AXDR_OK);

    ValuePtr twin = createValue(AXDR_TYPE_FLOAT64);
    EXPECT_EQ(axdr_value_set_double(twin.get(), 1e300), AXDR_OK);
}

TEST(CApiBuild, SettersRejectWrongTypesAndBadArguments) {
    ValuePtr unsignedValue = createValue(AXDR_TYPE_UNSIGNED);
    EXPECT_EQ(axdr_value_set_int64(unsignedValue.get(), 1), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_set_bool(unsignedValue.get(), 1), AXDR_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(axdr_value_set_double(unsignedValue.get(), 1.0), AXDR_ERROR_TYPE_MISMATCH);

    ValuePtr octets = createValue(AXDR_TYPE_OCTET_STRING);
    EXPECT_EQ(axdr_value_set_bytes(octets.get(), nullptr, 3), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_value_set_bytes(octets.get(), nullptr, 0), AXDR_OK);

    ValuePtr bits = createValue(AXDR_TYPE_BIT_STRING);
    const uint8_t oneByte[] = {0xFF};
    EXPECT_EQ(axdr_value_set_bit_string(bits.get(), oneByte, 1, 16), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_value_set_date_time(createValue(AXDR_TYPE_DATE_TIME).get(), nullptr),
              AXDR_ERROR_INVALID_ARGUMENT);
}

TEST(CApiBuild, CreateRejectsUnknownTypes) {
    AxdrValue* value = reinterpret_cast<AxdrValue*>(0x1);
    EXPECT_EQ(axdr_value_create(8, &value), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(value, nullptr);
    EXPECT_EQ(axdr_value_create(-1, &value), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_value_create(256, &value), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_value_create(AXDR_TYPE_UNSIGNED, nullptr), AXDR_ERROR_INVALID_ARGUMENT);
}

// ---------- Владение и ограничения ----------

TEST(CApiOwnership, AddChildTakesOwnershipEvenOnFailure) {
    // Под AddressSanitizer/LeakSanitizer ошибка владения (утечка или двойное освобождение) даст сбой.
    ValuePtr scalarParent = createValue(AXDR_TYPE_UNSIGNED);
    ValuePtr child = createValue(AXDR_TYPE_UNSIGNED);
    EXPECT_EQ(axdr_value_add_child(scalarParent.get(), child.release()), AXDR_ERROR_TYPE_MISMATCH);

    ValuePtr container = createValue(AXDR_TYPE_ARRAY);
    EXPECT_EQ(axdr_value_add_child(container.get(), nullptr), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(axdr_value_add_child(nullptr, createValue(AXDR_TYPE_NULL_DATA).release()),
              AXDR_ERROR_INVALID_ARGUMENT);
}

TEST(CApiOwnership, AddingValueToItselfIsRejectedWithoutDestroyingIt) {
    ValuePtr container = createValue(AXDR_TYPE_ARRAY);
    EXPECT_EQ(axdr_value_add_child(container.get(), container.get()), AXDR_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(encodeToHex(container.get()), "0100");  // значение осталось целым
}

TEST(CApiOwnership, ChildPointersStayValidWhileParentIsAlive) {
    ValuePtr root = parseHex("01 02 11 01 11 02");
    const AxdrValue* first = childAt(root.get(), 0);
    const AxdrValue* second = childAt(root.get(), 1);
    uint64_t number = 0;
    ASSERT_EQ(axdr_value_get_uint64(first, &number), AXDR_OK);
    EXPECT_EQ(number, 1u);
    ASSERT_EQ(axdr_value_get_uint64(second, &number), AXDR_OK);
    EXPECT_EQ(number, 2u);
}

TEST(CApiLimits, TreeHeightLimitMatchesParser) {
    ValuePtr accepted;
    EXPECT_EQ(buildNestedArrays(32, accepted), AXDR_OK);  // 32 контейнера + лист = 33 уровня
    ASSERT_TRUE(accepted);
    const std::string encoded = encodeToHex(accepted.get());
    EXPECT_FALSE(encoded.empty());
    ValuePtr reparsed = parseHex(encoded);  // парсер принимает то же, что строит API
    EXPECT_TRUE(reparsed);

    ValuePtr rejected;
    EXPECT_EQ(buildNestedArrays(33, rejected), AXDR_ERROR_LIMIT_EXCEEDED);
    EXPECT_FALSE(rejected);
}

// ---------- compact-array ----------

TEST(CApiCompactArray, ParsedDescriptionIsExposedAndRestorable) {
    ValuePtr parsed = parseHex("13 02 02 11 12 06 01 00 0A 02 00 14");
    ASSERT_TRUE(parsed);
    EXPECT_EQ(typeOf(parsed.get()), AXDR_TYPE_COMPACT_ARRAY);

    AxdrBuffer* rawDescription = nullptr;
    ASSERT_EQ(axdr_value_get_compact_description(parsed.get(), &rawDescription), AXDR_OK);
    BufferPtr description(rawDescription);
    ASSERT_TRUE(description);
    EXPECT_EQ(bufferToHex(description.get()), "02021112");  // structure{unsigned, long-unsigned}
}

TEST(CApiCompactArray, EmptyCompactArrayNeedsDescription) {
    ValuePtr empty = createValue(AXDR_TYPE_COMPACT_ARRAY);
    AxdrBuffer* buffer = reinterpret_cast<AxdrBuffer*>(0x1);
    EXPECT_EQ(axdr_encode(empty.get(), &buffer), AXDR_ERROR_ENCODE);
    EXPECT_EQ(buffer, nullptr);
    EXPECT_FALSE(lastError().empty());

    const uint8_t description[] = {0x11};  // unsigned
    ASSERT_EQ(axdr_value_set_compact_description(empty.get(), description, 1), AXDR_OK);
    EXPECT_EQ(encodeToHex(empty.get()), "131100");
}

TEST(CApiCompactArray, RoundTripOfParsedEmptyCompactArrayKeepsDescription) {
    ValuePtr parsed = parseHex("13 12 00");
    AxdrBuffer* rawDescription = nullptr;
    ASSERT_EQ(axdr_value_get_compact_description(parsed.get(), &rawDescription), AXDR_OK);
    BufferPtr description(rawDescription);
    ASSERT_TRUE(description);

    ValuePtr rebuilt = createValue(AXDR_TYPE_COMPACT_ARRAY);
    ASSERT_EQ(axdr_value_set_compact_description(rebuilt.get(), axdr_buffer_data(description.get()),
                                                 axdr_buffer_size(description.get())),
              AXDR_OK);
    EXPECT_EQ(encodeToHex(rebuilt.get()), "131200");
}

TEST(CApiCompactArray, BuiltFromElementsDerivesDescription) {
    ValuePtr compact = createValue(AXDR_TYPE_COMPACT_ARRAY);
    for (uint64_t number : {uint64_t{1}, uint64_t{2}, uint64_t{3}}) {
        ValuePtr element = createValue(AXDR_TYPE_LONG_UNSIGNED);
        ASSERT_EQ(axdr_value_set_uint64(element.get(), number), AXDR_OK);
        ASSERT_EQ(axdr_value_add_child(compact.get(), element.release()), AXDR_OK);
    }
    EXPECT_EQ(encodeToHex(compact.get()), "13120600010002" "0003");

    AxdrBuffer* noDescription = reinterpret_cast<AxdrBuffer*>(0x1);
    ASSERT_EQ(axdr_value_get_compact_description(compact.get(), &noDescription), AXDR_OK);
    EXPECT_EQ(noDescription, nullptr);  // явное описание не задавалось
}

TEST(CApiCompactArray, InvalidDescriptionIsRejected) {
    ValuePtr compact = createValue(AXDR_TYPE_COMPACT_ARRAY);
    const uint8_t unknownTag[] = {0x63};
    EXPECT_EQ(axdr_value_set_compact_description(compact.get(), unknownTag, 1), AXDR_ERROR_PARSE);
    const uint8_t trailing[] = {0x11, 0x11};
    EXPECT_EQ(axdr_value_set_compact_description(compact.get(), trailing, 2), AXDR_ERROR_PARSE);
    const uint8_t nested[] = {0x13};
    EXPECT_EQ(axdr_value_set_compact_description(compact.get(), nested, 1), AXDR_ERROR_PARSE);
    EXPECT_EQ(axdr_value_set_compact_description(compact.get(), nullptr, 0),
              AXDR_ERROR_INVALID_ARGUMENT);

    ValuePtr notCompact = createValue(AXDR_TYPE_ARRAY);
    const uint8_t unsignedTag[] = {0x11};
    EXPECT_EQ(axdr_value_set_compact_description(notCompact.get(), unsignedTag, 1),
              AXDR_ERROR_TYPE_MISMATCH);
}

// ---------- Многопоточность ----------

TEST(CApiThreads, LastErrorIsPerThread) {
    const uint8_t bad[] = {0x63};
    AxdrValue* value = nullptr;
    ASSERT_EQ(axdr_parse(bad, 1, &value), AXDR_ERROR_PARSE);
    const std::string mainThreadError = lastError();
    ASSERT_FALSE(mainThreadError.empty());

    std::string otherThreadError = "не заполнено";
    std::thread worker([&] { otherThreadError = lastError(); });
    worker.join();
    EXPECT_TRUE(otherThreadError.empty());   // в новом потоке ошибки ещё не было
    EXPECT_EQ(lastError(), mainThreadError);  // а в основном сохранилась
}

}  // namespace
