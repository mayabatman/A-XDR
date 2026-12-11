#include <gtest/gtest.h>
#include <gmock/gmock.h>
#include "axdr_parser.h"

// ---------- Вспомогательные функции ----------

static std::vector<uint8_t> hexToBytes(const std::string& text) {
    std::vector<uint8_t> bytes;
    std::string digits;
    for (char symbol : text) {
        if (std::isxdigit(static_cast<unsigned char>(symbol))) {
            digits.push_back(symbol);
        }
        else if (!std::isspace(static_cast<unsigned char>(symbol))) {
            throw axdr::ParseError("Недопустимый символ в hex-строке");
        }
    }
    if (digits.size() % 2 != 0) {
        throw axdr::ParseError("Нечётное число hex-цифр");
    }
    for (size_t position = 0; position < digits.size(); position += 2) {
        bytes.push_back(static_cast<uint8_t>(std::stoi(digits.substr(position, 2), nullptr, 16)));
    }
    return bytes;
}

static axdr::DataValue buildDemoValue() {
    using axdr::DataType;
    using axdr::makeContainer;
    using axdr::makeScalar;
    return axdr::makeContainer(
        axdr::DataType::Structure,
        { axdr::makeScalar(DataType::LongUnsigned, static_cast<uint16_t>(10)),
         axdr::makeScalar(DataType::OctetString, std::vector<uint8_t>{0x41, 0x42, 0x43}),
         axdr::makeScalar(DataType::Unsigned, static_cast<uint8_t>(5)),
         axdr::makeContainer(DataType::Array,
                       {axdr::makeScalar(DataType::Long, static_cast<int16_t>(-2)),
                        axdr::makeScalar(DataType::Long, static_cast<int16_t>(300))}) });
}

axdr::DataValue parseHex(const std::string& text) {
    return axdr::parse(hexToBytes(text));
}

// Кодирование разобранного значения обратно должно дать исходные байты.
void expectRoundTrip(const std::string& text) {
    const std::vector<uint8_t> original = hexToBytes(text);
    EXPECT_EQ(axdr::encode(axdr::parse(original)), original) << "hex: " << text;
}

// Разбор скаляра: проверяет тег, хранимый тип, значение и отсутствие потомков.
template <typename ContentType>
void expectScalar(const std::string& text, axdr::DataType expectedType,
    const ContentType& expectedValue, bool checkRoundTrip = true) {
    SCOPED_TRACE("hex: " + text);
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(parsed.type, expectedType);
    ASSERT_TRUE(std::holds_alternative<ContentType>(parsed.scalar));
    EXPECT_EQ(std::get<ContentType>(parsed.scalar), expectedValue);
    EXPECT_TRUE(parsed.children.empty());
    if (checkRoundTrip) {
        expectRoundTrip(text);
    }
}

void expectParseError(const std::string& text) {
    SCOPED_TRACE("hex: " + text);
    EXPECT_THROW(parseHex(text), axdr::ParseError);
}

// n вложенных контейнеров с тегом containerTag, внутри — null-data.
std::string buildNested(const std::string& containerPrefix, size_t levels) {
    std::string result;
    for (size_t level = 0; level < levels; ++level) {
        result += containerPrefix;
    }
    return result + "00";
}

// Значения-образцы для проверки обрезанных данных.
const std::vector<std::string>& sampleMessages() {
    static const std::vector<std::string> samples = {
        "00",
        "03 01",
        "04 0B FF A0",
        "05 FF FF FF FE",
        "06 00 01 00 00",
        "09 03 41 42 43",
        "09 81 03 41 42 43",
        "0A 03 61 62 63",
        "0C 02 D0 96",
        "0D 12",
        "0F 80",
        "10 FF FE",
        "11 05",
        "12 01 2C",
        "14 FF FF FF FF FF FF FF FE",
        "15 00 00 00 01 00 00 00 00",
        "16 07",
        "17 40 49 0F DB",
        "18 40 09 21 FB 54 44 2D 18",
        "19 07 E9 0C 08 02 0A 1E 00 00 FF C4 00",
        "1A 07 E9 0C 08 02",
        "1B 0A 1E 00 00",
        "FF",
        "01 03 12 00 01 12 00 02 12 00 03",
        "02 04 12 00 0A 09 03 41 42 43 11 05 01 02 10 FF FE 10 01 2C",
        "13 12 06 00 01 00 02 00 03",
        "13 02 02 11 12 06 01 00 0A 02 00 14",
        "13 0A 05 02 61 62 01 63",
    };
    return samples;
}

// ---------- Базовые тесты ----------


TEST(XDRTests, TestEncodeBack) {
    const std::string input = "02 04 12 00 0A 09 03 41 42 43 11 05 01 02 10 FF FE 10 01 2C";

    ASSERT_NO_THROW([&]() {
        const std::vector<uint8_t> original = hexToBytes(input);
        std::cout << "Parsing: " << axdr::toHex(original) << std::endl;
        const axdr::DataValue parsed = axdr::parse(original);
        std::cout << "Parsed:\n";
        axdr::print(parsed, std::cout);

        const std::vector<uint8_t> reencoded = axdr::encode(parsed);
        std::cout << "\nEncode back: " << axdr::toHex(reencoded) << std::endl;

        ASSERT_EQ(original, reencoded);

        }());

}
TEST(XDRTests, BuiltValueEncodesToExpectedBytes) {
    EXPECT_EQ(axdr::toHex(axdr::encode(buildDemoValue())),
        "020412000A09034142431105010210FFFE10012C");
}

// ---------- Простые типы ----------

TEST(XdrSimpleTypes, NullData) {
    expectScalar<std::monostate>("00", axdr::DataType::NullData, std::monostate{});
}

TEST(XdrSimpleTypes, DontCare) {
    expectScalar<std::monostate>("FF", axdr::DataType::DontCare, std::monostate{});
}

TEST(XdrSimpleTypes, BooleanFalseAndTrue) {
    expectScalar<bool>("03 00", axdr::DataType::Boolean, false);
    expectScalar<bool>("03 01", axdr::DataType::Boolean, true);
}

TEST(XdrSimpleTypes, BooleanAnyNonZeroByteIsTrue) {
    // Парсер терпим к значениям, отличным от 0x01; кодировщик нормализует их в 0x01.
    expectScalar<bool>("03 7F", axdr::DataType::Boolean, true, false);
    EXPECT_EQ(axdr::toHex(axdr::encode(parseHex("03 7F"))), "0301");
}

TEST(XdrSimpleTypes, BitString) {
    const axdr::DataValue parsed = parseHex("04 0B FF A0");
    EXPECT_EQ(parsed.type, axdr::DataType::BitString);
    ASSERT_TRUE(std::holds_alternative<axdr::BitString>(parsed.scalar));
    const axdr::BitString& bits = std::get<axdr::BitString>(parsed.scalar);
    EXPECT_EQ(bits.bitCount, 11u);
    EXPECT_THAT(bits.bytes, testing::ElementsAre(0xFF, 0xA0));
    expectRoundTrip("04 0B FF A0");
}

TEST(XdrSimpleTypes, BitStringEmpty) {
    const axdr::DataValue parsed = parseHex("04 00");
    const axdr::BitString& bits = std::get<axdr::BitString>(parsed.scalar);
    EXPECT_EQ(bits.bitCount, 0u);
    EXPECT_TRUE(bits.bytes.empty());
    expectRoundTrip("04 00");
}

TEST(XdrSimpleTypes, DoubleLong) {
    expectScalar<int32_t>("05 00 00 00 00", axdr::DataType::DoubleLong, 0);
    expectScalar<int32_t>("05 FF FF FF FF", axdr::DataType::DoubleLong, -1);
    expectScalar<int32_t>("05 7F FF FF FF", axdr::DataType::DoubleLong,
        std::numeric_limits<int32_t>::max());
    expectScalar<int32_t>("05 80 00 00 00", axdr::DataType::DoubleLong,
        std::numeric_limits<int32_t>::min());
}

TEST(XdrSimpleTypes, DoubleLongUnsigned) {
    expectScalar<uint32_t>("06 00 00 00 00", axdr::DataType::DoubleLongUnsigned, 0u);
    expectScalar<uint32_t>("06 00 01 00 00", axdr::DataType::DoubleLongUnsigned, 65536u);
    expectScalar<uint32_t>("06 FF FF FF FF", axdr::DataType::DoubleLongUnsigned,
        std::numeric_limits<uint32_t>::max());
}

TEST(XdrSimpleTypes, OctetString) {
    expectScalar<std::vector<uint8_t>>("09 03 41 42 43", axdr::DataType::OctetString,
        std::vector<uint8_t>{0x41, 0x42, 0x43});
}

TEST(XdrSimpleTypes, OctetStringEmpty) {
    expectScalar<std::vector<uint8_t>>("09 00", axdr::DataType::OctetString, std::vector<uint8_t>{});
}

TEST(XdrSimpleTypes, OctetStringWithZeroBytes) {
    expectScalar<std::vector<uint8_t>>("09 03 00 FF 00", axdr::DataType::OctetString,
        std::vector<uint8_t>{0x00, 0xFF, 0x00});
}

TEST(XdrSimpleTypes, VisibleString) {
    expectScalar<std::string>("0A 03 61 62 63", axdr::DataType::VisibleString, std::string("abc"));
}

TEST(XdrSimpleTypes, VisibleStringEmpty) {
    expectScalar<std::string>("0A 00", axdr::DataType::VisibleString, std::string());
}

TEST(XdrSimpleTypes, Utf8String) {
    // U+0416 «Ж» = D0 96
    expectScalar<std::string>("0C 02 D0 96", axdr::DataType::Utf8String, std::string("\xD0\x96"));
}

TEST(XdrSimpleTypes, Bcd) {
    expectScalar<int8_t>("0D 12", axdr::DataType::Bcd, static_cast<int8_t>(0x12));
}

TEST(XdrSimpleTypes, Integer) {
    expectScalar<int8_t>("0F 00", axdr::DataType::Integer, static_cast<int8_t>(0));
    expectScalar<int8_t>("0F 7F", axdr::DataType::Integer, static_cast<int8_t>(127));
    expectScalar<int8_t>("0F 80", axdr::DataType::Integer, static_cast<int8_t>(-128));
    expectScalar<int8_t>("0F FF", axdr::DataType::Integer, static_cast<int8_t>(-1));
}

TEST(XdrSimpleTypes, Long) {
    expectScalar<int16_t>("10 01 2C", axdr::DataType::Long, static_cast<int16_t>(300));
    expectScalar<int16_t>("10 FF FE", axdr::DataType::Long, static_cast<int16_t>(-2));
    expectScalar<int16_t>("10 7F FF", axdr::DataType::Long, std::numeric_limits<int16_t>::max());
    expectScalar<int16_t>("10 80 00", axdr::DataType::Long, std::numeric_limits<int16_t>::min());
}

TEST(XdrSimpleTypes, Unsigned) {
    expectScalar<uint8_t>("11 00", axdr::DataType::Unsigned, static_cast<uint8_t>(0));
    expectScalar<uint8_t>("11 FF", axdr::DataType::Unsigned, static_cast<uint8_t>(255));
}

TEST(XdrSimpleTypes, LongUnsigned) {
    expectScalar<uint16_t>("12 00 0A", axdr::DataType::LongUnsigned, static_cast<uint16_t>(10));
    expectScalar<uint16_t>("12 FF FF", axdr::DataType::LongUnsigned,
        std::numeric_limits<uint16_t>::max());
}

TEST(XdrSimpleTypes, Long64) {
    expectScalar<int64_t>("14 FF FF FF FF FF FF FF FE", axdr::DataType::Long64, int64_t{ -2 });
    expectScalar<int64_t>("14 7F FF FF FF FF FF FF FF", axdr::DataType::Long64,
        std::numeric_limits<int64_t>::max());
    expectScalar<int64_t>("14 80 00 00 00 00 00 00 00", axdr::DataType::Long64,
        std::numeric_limits<int64_t>::min());
}

TEST(XdrSimpleTypes, Long64Unsigned) {
    expectScalar<uint64_t>("15 00 00 00 01 00 00 00 00", axdr::DataType::Long64Unsigned,
        uint64_t{ 4294967296 });
    expectScalar<uint64_t>("15 FF FF FF FF FF FF FF FF", axdr::DataType::Long64Unsigned,
        std::numeric_limits<uint64_t>::max());
}

TEST(XdrSimpleTypes, Enum) {
    expectScalar<uint8_t>("16 07", axdr::DataType::Enum, static_cast<uint8_t>(7));
}

TEST(XdrSimpleTypes, Float32) {
    const axdr::DataValue parsed = parseHex("17 40 49 0F DB");
    EXPECT_EQ(parsed.type, axdr::DataType::Float32);
    ASSERT_TRUE(std::holds_alternative<float>(parsed.scalar));
    EXPECT_FLOAT_EQ(std::get<float>(parsed.scalar), 3.14159274f);
    expectRoundTrip("17 40 49 0F DB");
}

TEST(XdrSimpleTypes, Float64) {
    const axdr::DataValue parsed = parseHex("18 40 09 21 FB 54 44 2D 18");
    EXPECT_EQ(parsed.type, axdr::DataType::Float64);
    ASSERT_TRUE(std::holds_alternative<double>(parsed.scalar));
    EXPECT_DOUBLE_EQ(std::get<double>(parsed.scalar), 3.141592653589793);
    expectRoundTrip("18 40 09 21 FB 54 44 2D 18");
}

TEST(XdrSimpleTypes, DateTime) {
    const std::string text = "19 07 E9 0C 08 02 0A 1E 05 32 FF C4 01";
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(parsed.type, axdr::DataType::DateTime);
    ASSERT_TRUE(std::holds_alternative<axdr::DateTime>(parsed.scalar));
    const axdr::DateTime& stamp = std::get<axdr::DateTime>(parsed.scalar);
    EXPECT_EQ(stamp.year, 2025);
    EXPECT_EQ(stamp.month, 12);
    EXPECT_EQ(stamp.dayOfMonth, 8);
    EXPECT_EQ(stamp.dayOfWeek, 2);
    EXPECT_EQ(stamp.hour, 10);
    EXPECT_EQ(stamp.minute, 30);
    EXPECT_EQ(stamp.second, 5);
    EXPECT_EQ(stamp.hundredths, 50);
    EXPECT_EQ(stamp.deviation, -60);
    EXPECT_EQ(stamp.clockStatus, 1);
    expectRoundTrip(text);
}

TEST(XdrSimpleTypes, DateTimeWithUnspecifiedFields) {
    const std::string text = "19 FF FF FF FF FF FF FF FF FF 80 00 FF";
    const axdr::DataValue parsed = parseHex(text);
    const axdr::DateTime& stamp = std::get<axdr::DateTime>(parsed.scalar);
    EXPECT_EQ(stamp.year, 0xFFFF);
    EXPECT_EQ(stamp.deviation, std::numeric_limits<int16_t>::min());  // 0x8000 = не задано
    expectRoundTrip(text);
}

TEST(XdrSimpleTypes, Date) {
    const axdr::DataValue parsed = parseHex("1A 07 E9 0C 08 02");
    EXPECT_EQ(parsed.type, axdr::DataType::Date);
    ASSERT_TRUE(std::holds_alternative<axdr::Date>(parsed.scalar));
    const axdr::Date& date = std::get<axdr::Date>(parsed.scalar);
    EXPECT_EQ(date.year, 2025);
    EXPECT_EQ(date.month, 12);
    EXPECT_EQ(date.dayOfMonth, 8);
    EXPECT_EQ(date.dayOfWeek, 2);
    expectRoundTrip("1A 07 E9 0C 08 02");
}

TEST(XdrSimpleTypes, Time) {
    const axdr::DataValue parsed = parseHex("1B 0A 1E 05 32");
    EXPECT_EQ(parsed.type, axdr::DataType::Time);
    ASSERT_TRUE(std::holds_alternative<axdr::Time>(parsed.scalar));
    const axdr::Time& time = std::get<axdr::Time>(parsed.scalar);
    EXPECT_EQ(time.hour, 10);
    EXPECT_EQ(time.minute, 30);
    EXPECT_EQ(time.second, 5);
    EXPECT_EQ(time.hundredths, 50);
    expectRoundTrip("1B 0A 1E 05 32");
}

// ---------- Формы длины ----------

TEST(XdrLengthForms, OneByteLengthBoundary) {
    std::string text = "09 7F";
    for (int index = 0; index < 127; ++index) {
        text += " AA";
    }
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(std::get<std::vector<uint8_t>>(parsed.scalar).size(), 127u);
    expectRoundTrip(text);
}

TEST(XdrLengthForms, TwoByteLengthForm) {
    std::string text = "09 81 80";  // 128 байт: первая длина, требующая расширенной формы
    for (int index = 0; index < 128; ++index) {
        text += " AA";
    }
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(std::get<std::vector<uint8_t>>(parsed.scalar).size(), 128u);
    expectRoundTrip(text);
}

TEST(XdrLengthForms, ThreeByteLengthForm) {
    std::string text = "09 82 01 00";  // 256 байт
    for (int index = 0; index < 256; ++index) {
        text += " BB";
    }
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(std::get<std::vector<uint8_t>>(parsed.scalar).size(), 256u);
    expectRoundTrip(text);
}

// ---------- Сложные типы ----------

TEST(XdrComplexTypes, EmptyArrayAndStructure) {
    const axdr::DataValue emptyArray = parseHex("01 00");
    EXPECT_EQ(emptyArray.type, axdr::DataType::Array);
    EXPECT_TRUE(emptyArray.children.empty());
    expectRoundTrip("01 00");

    const axdr::DataValue emptyStructure = parseHex("02 00");
    EXPECT_EQ(emptyStructure.type, axdr::DataType::Structure);
    EXPECT_TRUE(emptyStructure.children.empty());
    expectRoundTrip("02 00");
}

TEST(XdrComplexTypes, HomogeneousArrayOfScalars) {
    const std::string text = "01 03 12 00 01 12 00 02 12 00 03";
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(parsed.type, axdr::DataType::Array);
    ASSERT_EQ(parsed.children.size(), 3u);
    for (size_t index = 0; index < parsed.children.size(); ++index) {
        EXPECT_EQ(parsed.children[index].type, axdr::DataType::LongUnsigned);
        EXPECT_EQ(std::get<uint16_t>(parsed.children[index].scalar), index + 1);
    }
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, HomogeneousArrayOfStructures) {
    // array[2] { structure{unsigned, visible-string}, structure{unsigned, visible-string} }
    const std::string text = "01 02  02 02 11 01 0A 01 41  02 02 11 02 0A 01 42";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    const char* expectedNames[] = { "A", "B" };
    for (size_t index = 0; index < parsed.children.size(); ++index) {
        const axdr::DataValue& element = parsed.children[index];
        EXPECT_EQ(element.type, axdr::DataType::Structure);
        ASSERT_EQ(element.children.size(), 2u);
        EXPECT_EQ(std::get<uint8_t>(element.children[0].scalar), index + 1);
        EXPECT_EQ(std::get<std::string>(element.children[1].scalar), expectedNames[index]);
    }
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, HeterogeneousStructure) {
    const std::string text = "02 04 12 00 0A 09 03 41 42 43 11 05 01 02 10 FF FE 10 01 2C";
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(parsed.type, axdr::DataType::Structure);
    ASSERT_EQ(parsed.children.size(), 4u);
    EXPECT_EQ(parsed.children[0].type, axdr::DataType::LongUnsigned);
    EXPECT_EQ(parsed.children[1].type, axdr::DataType::OctetString);
    EXPECT_EQ(parsed.children[2].type, axdr::DataType::Unsigned);
    EXPECT_EQ(parsed.children[3].type, axdr::DataType::Array);
    EXPECT_EQ(std::get<uint16_t>(parsed.children[0].scalar), 10);
    EXPECT_THAT(std::get<std::vector<uint8_t>>(parsed.children[1].scalar),
        testing::ElementsAre(0x41, 0x42, 0x43));
    EXPECT_EQ(std::get<uint8_t>(parsed.children[2].scalar), 5);
    ASSERT_EQ(parsed.children[3].children.size(), 2u);
    EXPECT_EQ(std::get<int16_t>(parsed.children[3].children[0].scalar), -2);
    EXPECT_EQ(std::get<int16_t>(parsed.children[3].children[1].scalar), 300);
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, StructureWithEveryTimeType) {
    const std::string text =
        "02 03 19 07 E9 0C 08 02 0A 1E 00 00 FF C4 00 1A 07 E9 0C 08 02 1B 0A 1E 00 00";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 3u);
    EXPECT_EQ(parsed.children[0].type, axdr::DataType::DateTime);
    EXPECT_EQ(parsed.children[1].type, axdr::DataType::Date);
    EXPECT_EQ(parsed.children[2].type, axdr::DataType::Time);
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, NestedStructureAndArray) {
    // structure { array{integer 1, integer 2}, structure{ boolean true, null-data } }
    const std::string text = "02 02 01 02 0F 01 0F 02 02 02 03 01 00";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    const axdr::DataValue& innerArray = parsed.children[0];
    const axdr::DataValue& innerStructure = parsed.children[1];
    EXPECT_EQ(innerArray.type, axdr::DataType::Array);
    ASSERT_EQ(innerArray.children.size(), 2u);
    EXPECT_EQ(std::get<int8_t>(innerArray.children[1].scalar), 2);
    EXPECT_EQ(innerStructure.type, axdr::DataType::Structure);
    ASSERT_EQ(innerStructure.children.size(), 2u);
    EXPECT_EQ(std::get<bool>(innerStructure.children[0].scalar), true);
    EXPECT_EQ(innerStructure.children[1].type, axdr::DataType::NullData);
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, ArrayWithMixedElementTypesIsAcceptedByParser) {
    const std::string text = "01 03 11 01 0A 01 41 03 01";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 3u);
    EXPECT_EQ(parsed.children[0].type, axdr::DataType::Unsigned);
    EXPECT_EQ(parsed.children[1].type, axdr::DataType::VisibleString);
    EXPECT_EQ(parsed.children[2].type, axdr::DataType::Boolean);
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, LargeArrayUsesExtendedCountForm) {
    std::string text = "01 81 C8";  // 200 элементов
    for (int index = 0; index < 200; ++index) {
        char element[8];
        std::snprintf(element, sizeof(element), " 11 %02X", index);
        text += element;
    }
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 200u);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[199].scalar), 199);
    expectRoundTrip(text);
}

TEST(XdrComplexTypes, DeepNestingAtTheLimitIsAccepted) {
    EXPECT_NO_THROW(parseHex(buildNested("01 01 ", 32)));
    EXPECT_NO_THROW(parseHex(buildNested("02 01 ", 32)));
}

// ---------- compact-array ----------

TEST(XdrCompactArray, HomogeneousScalars) {
    const std::string text = "13 12 06 00 01 00 02 00 03";
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(parsed.type, axdr::DataType::CompactArray);
    ASSERT_EQ(parsed.children.size(), 3u);
    for (size_t index = 0; index < parsed.children.size(); ++index) {
        EXPECT_EQ(parsed.children[index].type, axdr::DataType::LongUnsigned);
        EXPECT_EQ(std::get<uint16_t>(parsed.children[index].scalar), index + 1);
    }
    ASSERT_TRUE(parsed.compactDescription.has_value());
    EXPECT_EQ(parsed.compactDescription->type, axdr::DataType::LongUnsigned);
    expectRoundTrip(text);
}

TEST(XdrCompactArray, HomogeneousStructures) {
    const std::string text = "13 02 02 11 12 06 01 00 0A 02 00 14";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    EXPECT_EQ(parsed.children[0].type, axdr::DataType::Structure);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[0].children[0].scalar), 1);
    EXPECT_EQ(std::get<uint16_t>(parsed.children[0].children[1].scalar), 10);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[1].children[0].scalar), 2);
    EXPECT_EQ(std::get<uint16_t>(parsed.children[1].children[1].scalar), 20);
    expectRoundTrip(text);
}

TEST(XdrCompactArray, HeterogeneousStructureMembersShareOneDescription) {
    // Поля структуры разнотипные (unsigned, long, visible-string), а сами структуры однотипные.
    const std::string text = "13 02 03 11 10 0A 0A 01 FF FE 01 41  02 00 02 01 42";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    EXPECT_EQ(parsed.children[0].children[0].type, axdr::DataType::Unsigned);
    EXPECT_EQ(parsed.children[0].children[1].type, axdr::DataType::Long);
    EXPECT_EQ(parsed.children[0].children[2].type, axdr::DataType::VisibleString);
    EXPECT_EQ(std::get<int16_t>(parsed.children[0].children[1].scalar), -2);
    EXPECT_EQ(std::get<std::string>(parsed.children[1].children[2].scalar), "B");
}

TEST(XdrCompactArray, ArrayOfArrays) {
    // описание: array[2] of unsigned; содержимое: два массива по два элемента
    const std::string text = "13 01 00 02 11 04 01 02 03 04";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    EXPECT_EQ(parsed.children[0].type, axdr::DataType::Array);
    ASSERT_EQ(parsed.children[1].children.size(), 2u);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[1].children[0].scalar), 3);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[1].children[1].scalar), 4);
    expectRoundTrip(text);
}

TEST(XdrCompactArray, VariableLengthElements) {
    const std::string text = "13 0A 05 02 61 62 01 63";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    EXPECT_EQ(std::get<std::string>(parsed.children[0].scalar), "ab");
    EXPECT_EQ(std::get<std::string>(parsed.children[1].scalar), "c");
    expectRoundTrip(text);
}

TEST(XdrCompactArray, EmptyContents) {
    const std::string text = "13 11 00";
    const axdr::DataValue parsed = parseHex(text);
    EXPECT_EQ(parsed.type, axdr::DataType::CompactArray);
    EXPECT_TRUE(parsed.children.empty());
    ASSERT_TRUE(parsed.compactDescription.has_value());
    EXPECT_EQ(parsed.compactDescription->type, axdr::DataType::Unsigned);
    expectRoundTrip(text);
}

TEST(XdrCompactArray, EmbeddedIntoStructure) {
    const std::string text = "02 02 13 11 02 AA BB 11 05";
    const axdr::DataValue parsed = parseHex(text);
    ASSERT_EQ(parsed.children.size(), 2u);
    EXPECT_EQ(parsed.children[0].type, axdr::DataType::CompactArray);
    ASSERT_EQ(parsed.children[0].children.size(), 2u);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[0].children[1].scalar), 0xBB);
    EXPECT_EQ(std::get<uint8_t>(parsed.children[1].scalar), 5);
    expectRoundTrip(text);
}

TEST(XdrCompactArray, DescriptionWithNestedArraysWithinLimit) {
    std::string text = "13 ";
    for (int level = 0; level < 10; ++level) {
        text += "01 00 01 ";  // array[1] of ...
    }
    text += "11 00";
    EXPECT_NO_THROW(parseHex(text));
}

// ---------- Некорректные данные ----------

TEST(XdrInvalidData, EmptyInput) {
    EXPECT_THROW(axdr::parse(std::vector<uint8_t>{}), axdr::ParseError);
}

TEST(XdrInvalidData, UnknownTypeTags) {
    // 07 (floating-point старых редакций), 08, 0B, 0E, 1C, 63, FE не поддерживаются
    for (const char* tag : { "07", "08", "0B", "0E", "1C", "63", "FE" }) {
        expectParseError(std::string(tag) + " 00 00 00 00");
    }
}

TEST(XdrInvalidData, UnknownTagInsideContainer) {
    expectParseError("01 01 08");
    expectParseError("02 02 11 01 63 00");
}

TEST(XdrInvalidData, EveryProperPrefixOfValidMessageIsRejected) {
    // любой обрезанный фрагмент валидного сообщения некорректен.
    for (const std::string& message : sampleMessages()) {
        const std::vector<uint8_t> full = hexToBytes(message);
        ASSERT_NO_THROW(axdr::parse(full)) << "образец некорректен: " << message;
        for (size_t length = 0; length < full.size(); ++length) {
            const std::vector<uint8_t> prefix(full.begin(), full.begin() + length);
            EXPECT_THROW(axdr::parse(prefix), axdr::ParseError)
                << "образец " << message << ", длина префикса " << length;
        }
    }
}

TEST(XdrInvalidData, TrailingBytesAfterValue) {
    expectParseError("11 05 00");
    expectParseError("00 00");
    expectParseError("02 01 11 05 FF");
    expectParseError("13 11 00 00");
}

TEST(XdrInvalidData, MalformedLengthForms) {
    expectParseError("09 80");                       // 0x80: ноль байт длины
    expectParseError("09 85 00 00 00 00 01 41");     // 5 байт длины (максимум 4)
    expectParseError("09 FF 00");                    // 127 байт длины
    expectParseError("09 81");                       // не хватает байта длины
    expectParseError("09 83 00 00");                 // не хватает байтов длины
}

TEST(XdrInvalidData, StringLengthExceedsData) {
    expectParseError("09 05 41 42");
    expectParseError("0A 03 61 62");
    expectParseError("0C 02 D0");
    expectParseError("09 84 FF FF FF FF 41");        // длина около 4 ГБ при 1 байте данных
}

TEST(XdrInvalidData, BitStringLengthExceedsData) {
    expectParseError("04 10 FF");                    // 16 бит требуют 2 байта
    expectParseError("04 08");                       // 8 бит требуют 1 байт
}

TEST(XdrInvalidData, ContainerCountExceedsData) {
    expectParseError("01 05 11 01");
    expectParseError("02 03 11 01 11 02");
    expectParseError("01 84 FF FF FF FF");           // огромный счётчик не должен резервировать память
    expectParseError("02 84 FF FF FF FF 11 01");
    expectParseError("01 01");                       // счётчик 1, но элемента нет
}

TEST(XdrInvalidData, FixedSizeValuesAreTruncated) {
    expectParseError("03");
    expectParseError("0F");
    expectParseError("10 01");
    expectParseError("12 01");
    expectParseError("05 00 00 00");
    expectParseError("06 00 00 00");
    expectParseError("14 00 00 00 00 00 00 00");
    expectParseError("17 40 49 0F");
    expectParseError("18 40 09 21 FB 54 44 2D");
    expectParseError("19 07 E9 0C 08 02 0A 1E 00 00 FF C4");
    expectParseError("1A 07 E9 0C 08");
    expectParseError("1B 0A 1E 00");
}

TEST(XdrInvalidData, CompactArrayUnknownTypeInDescription) {
    expectParseError("13 08 00");
    expectParseError("13 63 00");
    expectParseError("13 02 01 63 00");              // структура с неизвестным полем
}

TEST(XdrInvalidData, CompactArrayNestedInDescription) {
    expectParseError("13 13 00");                    // compact-array не может быть в описании
    expectParseError("13 02 01 13 00");
}

TEST(XdrInvalidData, CompactArrayIncompleteDescription) {
    expectParseError("13");
    expectParseError("13 01 00");                    // у массива нет размера и типа элемента
    expectParseError("13 01 00 02");                 // нет типа элемента
    expectParseError("13 02 03 11 11");              // три поля заявлено, описано два
    expectParseError("13 02 7F");                    // число полей больше размера данных
}

TEST(XdrInvalidData, CompactArrayContentsLengthExceedsData) {
    expectParseError("13 11 05 01");
    expectParseError("13 11");
}

TEST(XdrInvalidData, CompactArrayContentsNotWholeNumberOfElements) {
    expectParseError("13 12 03 00 01 00");          // второй long-unsigned обрезан
    expectParseError("13 02 02 11 12 04 01 00 0A 02");
}

TEST(XdrInvalidData, CompactArrayZeroSizeElementDoesNotHang) {
    expectParseError("13 00 02 00 00");              // null-data в описании, содержимое непустое
    expectParseError("13 FF 01 00");
}

TEST(XdrInvalidData, CompactArrayDescriptionNestingTooDeep) {
    std::string text = "13 ";
    for (int level = 0; level < 40; ++level) {
        text += "01 00 01 ";
    }
    text += "11 00";
    expectParseError(text);
}

TEST(XdrInvalidData, ContainersNestedTooDeep) {
    expectParseError(buildNested("01 01 ", 33));
    expectParseError(buildNested("02 01 ", 33));
    expectParseError(buildNested("01 01 02 01 ", 17));  // смешанная вложенность: 34 уровня
}

TEST(XdrInvalidData, ExtremelyDeepNestingFailsCleanlyWithoutStackOverflow) {
    expectParseError(buildNested("01 01 ", 100000));
}

TEST(XdrInvalidData, InvalidHexTextIsRejectedByTestHelper) {
    EXPECT_THROW(hexToBytes("ZZ"), axdr::ParseError);
    EXPECT_THROW(hexToBytes("0"), axdr::ParseError);
    EXPECT_THROW(hexToBytes("1 2 3"), axdr::ParseError);
}

// ---------- Ошибки кодировщика, связанные с вложенностью и типами ----------

TEST(XdrEncoderErrors, NestingTooDeep) {
    axdr::DataValue value = axdr::makeScalar(axdr::DataType::NullData, std::monostate{});
    for (int level = 0; level < 40; ++level) {
        value = axdr::makeContainer(axdr::DataType::Array, { value });
    }
    EXPECT_THROW(axdr::encode(value), axdr::EncodeError);
}

TEST(XdrEncoderErrors, ScalarTypeDoesNotMatchTag) {
    EXPECT_THROW(axdr::encode(axdr::makeScalar(axdr::DataType::Unsigned, static_cast<int8_t>(5))),
        axdr::EncodeError);
    EXPECT_THROW(axdr::encode(axdr::makeScalar(axdr::DataType::Long, static_cast<uint16_t>(5))),
        axdr::EncodeError);
}

TEST(XdrEncoderErrors, CompactArrayWithElementsOfDifferentShapes) {
    const axdr::DataValue value = axdr::makeContainer(
        axdr::DataType::CompactArray,
        { axdr::makeScalar(axdr::DataType::Unsigned, static_cast<uint8_t>(1)),
         axdr::makeScalar(axdr::DataType::LongUnsigned, static_cast<uint16_t>(2)) });
    EXPECT_THROW(axdr::encode(value), axdr::EncodeError);
}

TEST(XdrEncoderErrors, EmptyCompactArrayWithoutDescription) {
    EXPECT_THROW(axdr::encode(axdr::makeContainer(axdr::DataType::CompactArray, {})),
        axdr::EncodeError);
}