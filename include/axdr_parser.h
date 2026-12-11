#pragma once
// Парсер A-XDR (DLMS/COSEM, IEC 62056-6-2) на C++17.
// Сборка: g++ -std=c++17 -Wall -Wextra -O2 axdr_parser.cpp -o axdr_parser
// Запуск: ./axdr_parser "02 03 12 00 0A 09 03 41 42 43 11 05"

#include <cstddef>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace axdr {

constexpr size_t kMaxDepth = 32;

// Теги типов Data из COSEM.
enum class DataType : uint8_t {
    NullData = 0,
    Array = 1,
    Structure = 2,
    Boolean = 3,
    BitString = 4,
    DoubleLong = 5,
    DoubleLongUnsigned = 6,
    OctetString = 9,
    VisibleString = 10,
    Utf8String = 12,
    Bcd = 13,
    Integer = 15,
    Long = 16,
    Unsigned = 17,
    LongUnsigned = 18,
    CompactArray = 19,
    Long64 = 20,
    Long64Unsigned = 21,
    Enum = 22,
    Float32 = 23,
    Float64 = 24,
    DateTime = 25,
    Date = 26,
    Time = 27,
    DontCare = 255
};

class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct BitString {
    size_t bitCount = 0;
    std::vector<uint8_t> bytes;
};

struct DateTime {
    uint16_t year = 0;  // 0xFFFF = не задано
    uint8_t month = 0;
    uint8_t dayOfMonth = 0;
    uint8_t dayOfWeek = 0;
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    uint8_t hundredths = 0;
    int16_t deviation = 0;  // минуты; 0x8000 = не задано
    uint8_t clockStatus = 0;
};

struct Date {
    uint16_t year = 0;
    uint8_t month = 0;
    uint8_t dayOfMonth = 0;
    uint8_t dayOfWeek = 0;
};

struct Time {
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    uint8_t hundredths = 0;
};

using Scalar = std::variant<std::monostate, bool, int8_t, int16_t, int32_t, int64_t,
                            uint8_t, uint16_t, uint32_t, uint64_t, float, double,
                            std::string, std::vector<uint8_t>, BitString, DateTime,
                            Date, Time>;

// Описание типа для compact-array (элементы идут без тегов).
struct TypeDescription {
    DataType type = DataType::NullData;
    uint16_t arraySize = 0;                // для Array
    std::vector<TypeDescription> members;  // Array: 1 элемент; Structure: N
};

// Значение: скаляр либо список дочерних (array / structure / compact-array).
struct DataValue {
    DataType type = DataType::NullData;
    Scalar scalar;
    std::vector<DataValue> children;
    // Только для compact-array. Если не задано, кодировщик выводит описание
    // из первого элемента (все элементы обязаны иметь одинаковую форму).
    std::optional<TypeDescription> compactDescription;
};

class ByteReader {
public:
    ByteReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    size_t remaining() const { return size_ - position_; }

    uint8_t readByte() {
        require(1);
        return data_[position_++];
    }

    uint64_t readUnsigned(size_t byteCount) {
        require(byteCount);
        uint64_t result = 0;
        for (size_t index = 0; index < byteCount; ++index) {
            result = (result << 8) | data_[position_++];
        }
        return result;
    }

    std::vector<uint8_t> readBytes(size_t count) {
        require(count);
        std::vector<uint8_t> result(data_ + position_, data_ + position_ + count);
        position_ += count;
        return result;
    }

    // Длина A-XDR: <0x80 — сама длина; иначе 0x80|N, далее N байт big-endian.
    size_t readLength() {
        const uint8_t first = readByte();
        if (first < 0x80) {
            return first;
        }
        const size_t lengthBytes = first & 0x7F;
        if (lengthBytes == 0 || lengthBytes > 4) {
            throw ParseError("Недопустимая форма длины A-XDR");
        }
        return static_cast<size_t>(readUnsigned(lengthBytes));
    }

private:
    void require(size_t count) const {
        if (count > remaining()) {
            throw ParseError("Неожиданный конец данных");
        }
    }

    const uint8_t* data_;
    size_t size_;
    size_t position_ = 0;
};

namespace detail {

inline bool isScalarType(DataType type) {
    switch (type) {
        case DataType::NullData: case DataType::Boolean: case DataType::BitString:
        case DataType::DoubleLong: case DataType::DoubleLongUnsigned:
        case DataType::OctetString: case DataType::VisibleString:
        case DataType::Utf8String: case DataType::Bcd: case DataType::Integer:
        case DataType::Long: case DataType::Unsigned: case DataType::LongUnsigned:
        case DataType::Long64: case DataType::Long64Unsigned: case DataType::Enum:
        case DataType::Float32: case DataType::Float64: case DataType::DateTime:
        case DataType::Date: case DataType::Time: case DataType::DontCare:
            return true;
        default:
            return false;
    }
}

inline float bitsToFloat(uint32_t bits) {
    float result;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}

inline double bitsToDouble(uint64_t bits) {
    double result;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}

inline Scalar parseScalarBody(ByteReader& reader, DataType type) {
    switch (type) {
        case DataType::NullData:
        case DataType::DontCare:
            return std::monostate{};
        case DataType::Boolean:
            return reader.readByte() != 0;
        case DataType::Integer:
        case DataType::Bcd:
            return static_cast<int8_t>(reader.readByte());
        case DataType::Long:
            return static_cast<int16_t>(reader.readUnsigned(2));
        case DataType::DoubleLong:
            return static_cast<int32_t>(reader.readUnsigned(4));
        case DataType::Long64:
            return static_cast<int64_t>(reader.readUnsigned(8));
        case DataType::Unsigned:
        case DataType::Enum:
            return reader.readByte();
        case DataType::LongUnsigned:
            return static_cast<uint16_t>(reader.readUnsigned(2));
        case DataType::DoubleLongUnsigned:
            return static_cast<uint32_t>(reader.readUnsigned(4));
        case DataType::Long64Unsigned:
            return reader.readUnsigned(8);
        case DataType::Float32:
            return bitsToFloat(static_cast<uint32_t>(reader.readUnsigned(4)));
        case DataType::Float64:
            return bitsToDouble(reader.readUnsigned(8));
        case DataType::OctetString:
            return reader.readBytes(reader.readLength());
        case DataType::VisibleString:
        case DataType::Utf8String: {
            const std::vector<uint8_t> raw = reader.readBytes(reader.readLength());
            return std::string(raw.begin(), raw.end());
        }
        case DataType::BitString: {
            BitString result;
            result.bitCount = reader.readLength();
            result.bytes = reader.readBytes((result.bitCount + 7) / 8);
            return result;
        }
        case DataType::DateTime: {
            DateTime result;
            result.year = static_cast<uint16_t>(reader.readUnsigned(2));
            result.month = reader.readByte();
            result.dayOfMonth = reader.readByte();
            result.dayOfWeek = reader.readByte();
            result.hour = reader.readByte();
            result.minute = reader.readByte();
            result.second = reader.readByte();
            result.hundredths = reader.readByte();
            result.deviation = static_cast<int16_t>(reader.readUnsigned(2));
            result.clockStatus = reader.readByte();
            return result;
        }
        case DataType::Date: {
            Date result;
            result.year = static_cast<uint16_t>(reader.readUnsigned(2));
            result.month = reader.readByte();
            result.dayOfMonth = reader.readByte();
            result.dayOfWeek = reader.readByte();
            return result;
        }
        case DataType::Time: {
            Time result;
            result.hour = reader.readByte();
            result.minute = reader.readByte();
            result.second = reader.readByte();
            result.hundredths = reader.readByte();
            return result;
        }
        default:
            throw ParseError("Не скалярный тип");
    }
}

inline TypeDescription parseTypeDescription(ByteReader& reader, size_t depth) {
    if (depth > kMaxDepth) {
        throw ParseError("Слишком глубокая вложенность");
    }
    TypeDescription description;
    description.type = static_cast<DataType>(reader.readByte());
    if (description.type == DataType::Array) {
        description.arraySize = static_cast<uint16_t>(reader.readUnsigned(2));
        description.members.push_back(parseTypeDescription(reader, depth + 1));
    } else if (description.type == DataType::Structure) {
        const size_t memberCount = reader.readLength();
        if (memberCount > reader.remaining()) {
            throw ParseError("Число полей структуры больше размера данных");
        }
        for (size_t memberIndex = 0; memberIndex < memberCount; ++memberIndex) {
            description.members.push_back(parseTypeDescription(reader, depth + 1));
        }
    } else if (!isScalarType(description.type)) {
        throw ParseError("Неизвестный тип в описании compact-array");
    }
    return description;
}

inline DataValue parseUntagged(ByteReader& reader, const TypeDescription& description,
                               size_t depth) {
    if (depth > kMaxDepth) {
        throw ParseError("Слишком глубокая вложенность");
    }
    DataValue value;
    value.type = description.type;
    if (description.type == DataType::Array) {
        for (size_t elementIndex = 0; elementIndex < description.arraySize; ++elementIndex) {
            value.children.push_back(
                parseUntagged(reader, description.members.front(), depth + 1));
        }
    } else if (description.type == DataType::Structure) {
        for (const TypeDescription& member : description.members) {
            value.children.push_back(parseUntagged(reader, member, depth + 1));
        }
    } else {
        value.scalar = parseScalarBody(reader, description.type);
    }
    return value;
}

inline DataValue parseTagged(ByteReader& reader, size_t depth) {
    if (depth > kMaxDepth) {
        throw ParseError("Слишком глубокая вложенность");
    }
    DataValue value;
    value.type = static_cast<DataType>(reader.readByte());

    if (value.type == DataType::Array || value.type == DataType::Structure) {
        const size_t elementCount = reader.readLength();
        if (elementCount > reader.remaining()) {  // каждый элемент занимает >= 1 байта
            throw ParseError("Число элементов больше размера данных");
        }
        value.children.reserve(elementCount);
        for (size_t elementIndex = 0; elementIndex < elementCount; ++elementIndex) {
            value.children.push_back(parseTagged(reader, depth + 1));
        }
    } else if (value.type == DataType::CompactArray) {
        const TypeDescription description = parseTypeDescription(reader, depth + 1);
        value.compactDescription = description;
        const std::vector<uint8_t> contents = reader.readBytes(reader.readLength());
        ByteReader contentsReader(contents.data(), contents.size());
        while (contentsReader.remaining() > 0) {
            const size_t before = contentsReader.remaining();
            value.children.push_back(parseUntagged(contentsReader, description, depth + 1));
            if (contentsReader.remaining() == before) {
                throw ParseError("Элемент compact-array нулевого размера");
            }
        }
    } else if (isScalarType(value.type)) {
        value.scalar = parseScalarBody(reader, value.type);
    } else {
        throw ParseError("Неизвестный тег типа: " + std::to_string(static_cast<int>(value.type)));
    }
    return value;
}

}  // namespace detail

// Разбор одного значения; требует, чтобы данные закончились ровно на его конце.
inline DataValue parse(const std::vector<uint8_t>& data) {
    ByteReader reader(data.data(), data.size());
    DataValue value = detail::parseTagged(reader, 0);
    if (reader.remaining() != 0) {
        throw ParseError("После значения остались лишние байты");
    }
    return value;
}

// ---------- Вывод ----------

inline const char* typeName(DataType type) {
    switch (type) {
        case DataType::NullData: return "null-data";
        case DataType::Array: return "array";
        case DataType::Structure: return "structure";
        case DataType::Boolean: return "boolean";
        case DataType::BitString: return "bit-string";
        case DataType::DoubleLong: return "double-long";
        case DataType::DoubleLongUnsigned: return "double-long-unsigned";
        case DataType::OctetString: return "octet-string";
        case DataType::VisibleString: return "visible-string";
        case DataType::Utf8String: return "utf8-string";
        case DataType::Bcd: return "bcd";
        case DataType::Integer: return "integer";
        case DataType::Long: return "long";
        case DataType::Unsigned: return "unsigned";
        case DataType::LongUnsigned: return "long-unsigned";
        case DataType::CompactArray: return "compact-array";
        case DataType::Long64: return "long64";
        case DataType::Long64Unsigned: return "long64-unsigned";
        case DataType::Enum: return "enum";
        case DataType::Float32: return "float32";
        case DataType::Float64: return "float64";
        case DataType::DateTime: return "date-time";
        case DataType::Date: return "date";
        case DataType::Time: return "time";
        case DataType::DontCare: return "dont-care";
    }
    return "unknown";
}

inline std::string toHex(const std::vector<uint8_t>& bytes) {
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::uppercase;
    for (uint8_t byte : bytes) {
        stream << std::setw(2) << static_cast<int>(byte);
    }
    return stream.str();
}

inline std::string scalarToString(const Scalar& scalar) {
    std::ostringstream stream;
    std::visit(
        [&stream](const auto& content) {
            using ContentType = std::decay_t<decltype(content)>;
            if constexpr (std::is_same_v<ContentType, std::monostate>) {
                stream << "-";
            } else if constexpr (std::is_same_v<ContentType, bool>) {
                stream << (content ? "true" : "false");
            } else if constexpr (std::is_same_v<ContentType, int8_t> ||
                                 std::is_same_v<ContentType, uint8_t>) {
                stream << static_cast<int>(content);
            } else if constexpr (std::is_same_v<ContentType, std::string>) {
                stream << '"' << content << '"';
            } else if constexpr (std::is_same_v<ContentType, std::vector<uint8_t>>) {
                stream << "0x" << toHex(content);
            } else if constexpr (std::is_same_v<ContentType, BitString>) {
                stream << content.bitCount << " bit, 0x" << toHex(content.bytes);
            } else if constexpr (std::is_same_v<ContentType, DateTime>) {
                stream << content.year << '-' << static_cast<int>(content.month) << '-'
                       << static_cast<int>(content.dayOfMonth) << ' '
                       << static_cast<int>(content.hour) << ':'
                       << static_cast<int>(content.minute) << ':'
                       << static_cast<int>(content.second) << '.'
                       << static_cast<int>(content.hundredths)
                       << " dev=" << content.deviation
                       << " status=" << static_cast<int>(content.clockStatus);
            } else if constexpr (std::is_same_v<ContentType, Date>) {
                stream << content.year << '-' << static_cast<int>(content.month) << '-'
                       << static_cast<int>(content.dayOfMonth)
                       << " dow=" << static_cast<int>(content.dayOfWeek);
            } else if constexpr (std::is_same_v<ContentType, Time>) {
                stream << static_cast<int>(content.hour) << ':'
                       << static_cast<int>(content.minute) << ':'
                       << static_cast<int>(content.second) << '.'
                       << static_cast<int>(content.hundredths);
            } else {
                stream << content;
            }
        },
        scalar);
    return stream.str();
}

inline void print(const DataValue& value, std::ostream& output, size_t indent = 0) {
    output << std::string(indent * 2, ' ') << typeName(value.type);
    const bool isContainer = value.type == DataType::Array ||
                             value.type == DataType::Structure ||
                             value.type == DataType::CompactArray;
    if (isContainer) {
        output << " [" << value.children.size() << "]\n";
        for (const DataValue& child : value.children) {
            print(child, output, indent + 1);
        }
    } else {
        output << ": " << scalarToString(value.scalar) << '\n';
    }
}

// ---------- Кодирование ----------

class EncodeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace encode_detail {

inline void writeUnsigned(std::vector<uint8_t>& output, uint64_t value, size_t byteCount) {
    for (size_t shiftIndex = byteCount; shiftIndex > 0; --shiftIndex) {
        output.push_back(static_cast<uint8_t>(value >> ((shiftIndex - 1) * 8)));
    }
}

// Каноничная (минимальная) форма длины A-XDR.
inline void writeLength(std::vector<uint8_t>& output, size_t length) {
    if (length < 0x80) {
        output.push_back(static_cast<uint8_t>(length));
        return;
    }
    if (static_cast<uint64_t>(length) > 0xFFFFFFFFULL) {
        throw EncodeError("Длина не помещается в 4 байта");
    }
    size_t lengthBytes = 1;
    while (lengthBytes < 4 && (length >> (lengthBytes * 8)) != 0) {
        ++lengthBytes;
    }
    output.push_back(static_cast<uint8_t>(0x80 | lengthBytes));
    writeUnsigned(output, length, lengthBytes);
}

template <typename ContentType>
const ContentType& requireScalar(const DataValue& value) {
    const ContentType* content = std::get_if<ContentType>(&value.scalar);
    if (content == nullptr) {
        throw EncodeError(std::string("Тип значения в variant не соответствует тегу ") +
                          typeName(value.type));
    }
    return *content;
}

inline uint32_t floatToBits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline uint64_t doubleToBits(double value) {
    uint64_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline void writeBytesWithLength(std::vector<uint8_t>& output, const uint8_t* data,
                                 size_t size) {
    writeLength(output, size);
    output.insert(output.end(), data, data + size);
}

inline void writeScalarBody(std::vector<uint8_t>& output, const DataValue& value) {
    switch (value.type) {
        case DataType::NullData:
        case DataType::DontCare:
            requireScalar<std::monostate>(value);
            return;
        case DataType::Boolean:
            output.push_back(requireScalar<bool>(value) ? 1 : 0);
            return;
        case DataType::Integer:
        case DataType::Bcd:
            output.push_back(static_cast<uint8_t>(requireScalar<int8_t>(value)));
            return;
        case DataType::Long:
            writeUnsigned(output, static_cast<uint16_t>(requireScalar<int16_t>(value)), 2);
            return;
        case DataType::DoubleLong:
            writeUnsigned(output, static_cast<uint32_t>(requireScalar<int32_t>(value)), 4);
            return;
        case DataType::Long64:
            writeUnsigned(output, static_cast<uint64_t>(requireScalar<int64_t>(value)), 8);
            return;
        case DataType::Unsigned:
        case DataType::Enum:
            output.push_back(requireScalar<uint8_t>(value));
            return;
        case DataType::LongUnsigned:
            writeUnsigned(output, requireScalar<uint16_t>(value), 2);
            return;
        case DataType::DoubleLongUnsigned:
            writeUnsigned(output, requireScalar<uint32_t>(value), 4);
            return;
        case DataType::Long64Unsigned:
            writeUnsigned(output, requireScalar<uint64_t>(value), 8);
            return;
        case DataType::Float32:
            writeUnsigned(output, floatToBits(requireScalar<float>(value)), 4);
            return;
        case DataType::Float64:
            writeUnsigned(output, doubleToBits(requireScalar<double>(value)), 8);
            return;
        case DataType::OctetString: {
            const std::vector<uint8_t>& bytes = requireScalar<std::vector<uint8_t>>(value);
            writeBytesWithLength(output, bytes.data(), bytes.size());
            return;
        }
        case DataType::VisibleString:
        case DataType::Utf8String: {
            const std::string& text = requireScalar<std::string>(value);
            writeBytesWithLength(output, reinterpret_cast<const uint8_t*>(text.data()),
                                 text.size());
            return;
        }
        case DataType::BitString: {
            const BitString& bits = requireScalar<BitString>(value);
            if (bits.bytes.size() != (bits.bitCount + 7) / 8) {
                throw EncodeError("Размер bit-string не соответствует числу бит");
            }
            writeLength(output, bits.bitCount);
            output.insert(output.end(), bits.bytes.begin(), bits.bytes.end());
            return;
        }
        case DataType::DateTime: {
            const DateTime& stamp = requireScalar<DateTime>(value);
            writeUnsigned(output, stamp.year, 2);
            output.push_back(stamp.month);
            output.push_back(stamp.dayOfMonth);
            output.push_back(stamp.dayOfWeek);
            output.push_back(stamp.hour);
            output.push_back(stamp.minute);
            output.push_back(stamp.second);
            output.push_back(stamp.hundredths);
            writeUnsigned(output, static_cast<uint16_t>(stamp.deviation), 2);
            output.push_back(stamp.clockStatus);
            return;
        }
        case DataType::Date: {
            const Date& date = requireScalar<Date>(value);
            writeUnsigned(output, date.year, 2);
            output.push_back(date.month);
            output.push_back(date.dayOfMonth);
            output.push_back(date.dayOfWeek);
            return;
        }
        case DataType::Time: {
            const Time& time = requireScalar<Time>(value);
            output.push_back(time.hour);
            output.push_back(time.minute);
            output.push_back(time.second);
            output.push_back(time.hundredths);
            return;
        }
        default:
            throw EncodeError("Не скалярный тип");
    }
}

inline bool sameDescription(const TypeDescription& left, const TypeDescription& right) {
    if (left.type != right.type || left.members.size() != right.members.size()) {
        return false;
    }
    if (left.type == DataType::Array && left.arraySize != right.arraySize) {
        return false;
    }
    for (size_t memberIndex = 0; memberIndex < left.members.size(); ++memberIndex) {
        if (!sameDescription(left.members[memberIndex], right.members[memberIndex])) {
            return false;
        }
    }
    return true;
}

// Выводит описание типа из значения (для compact-array без явного описания).
inline TypeDescription describe(const DataValue& value, size_t depth) {
    if (depth > kMaxDepth) {
        throw EncodeError("Слишком глубокая вложенность");
    }
    TypeDescription description;
    description.type = value.type;
    if (value.type == DataType::Array) {
        if (value.children.empty()) {
            throw EncodeError("Нельзя вывести тип элементов пустого массива внутри compact-array");
        }
        if (value.children.size() > 0xFFFF) {
            throw EncodeError("Массив в compact-array длиннее 65535 элементов");
        }
        description.arraySize = static_cast<uint16_t>(value.children.size());
        description.members.push_back(describe(value.children.front(), depth + 1));
        for (const DataValue& child : value.children) {
            if (!sameDescription(describe(child, depth + 1), description.members.front())) {
                throw EncodeError("Элементы массива в compact-array разной формы");
            }
        }
    } else if (value.type == DataType::Structure) {
        for (const DataValue& child : value.children) {
            description.members.push_back(describe(child, depth + 1));
        }
    } else if (!detail::isScalarType(value.type)) {
        throw EncodeError("Недопустимый тип внутри compact-array");
    }
    return description;
}

inline void writeTypeDescription(std::vector<uint8_t>& output,
                                 const TypeDescription& description, size_t depth) {
    if (depth > kMaxDepth) {
        throw EncodeError("Слишком глубокая вложенность");
    }
    output.push_back(static_cast<uint8_t>(description.type));
    if (description.type == DataType::Array) {
        if (description.members.size() != 1) {
            throw EncodeError("Описание массива должно содержать ровно один тип элемента");
        }
        writeUnsigned(output, description.arraySize, 2);
        writeTypeDescription(output, description.members.front(), depth + 1);
    } else if (description.type == DataType::Structure) {
        writeLength(output, description.members.size());
        for (const TypeDescription& member : description.members) {
            writeTypeDescription(output, member, depth + 1);
        }
    } else if (!detail::isScalarType(description.type)) {
        throw EncodeError("Недопустимый тип в описании compact-array");
    }
}

inline void writeUntagged(std::vector<uint8_t>& output, const DataValue& value,
                          const TypeDescription& description, size_t depth) {
    if (depth > kMaxDepth) {
        throw EncodeError("Слишком глубокая вложенность");
    }
    if (value.type != description.type) {
        throw EncodeError("Значение не соответствует описанию типа compact-array");
    }
    if (description.type == DataType::Array) {
        if (value.children.size() != description.arraySize) {
            throw EncodeError("Размер массива не соответствует описанию compact-array");
        }
        for (const DataValue& child : value.children) {
            writeUntagged(output, child, description.members.front(), depth + 1);
        }
    } else if (description.type == DataType::Structure) {
        if (value.children.size() != description.members.size()) {
            throw EncodeError("Число полей структуры не соответствует описанию compact-array");
        }
        for (size_t memberIndex = 0; memberIndex < description.members.size(); ++memberIndex) {
            writeUntagged(output, value.children[memberIndex], description.members[memberIndex],
                          depth + 1);
        }
    } else {
        writeScalarBody(output, value);
    }
}

inline void writeTagged(std::vector<uint8_t>& output, const DataValue& value, size_t depth) {
    if (depth > kMaxDepth) {
        throw EncodeError("Слишком глубокая вложенность");
    }
    if (value.type == DataType::Array || value.type == DataType::Structure) {
        output.push_back(static_cast<uint8_t>(value.type));
        writeLength(output, value.children.size());
        for (const DataValue& child : value.children) {
            writeTagged(output, child, depth + 1);
        }
    } else if (value.type == DataType::CompactArray) {
        TypeDescription description;
        if (value.compactDescription.has_value()) {
            description = *value.compactDescription;
        } else if (!value.children.empty()) {
            description = describe(value.children.front(), depth + 1);
        } else {
            throw EncodeError("Для пустого compact-array нужно задать compactDescription");
        }
        output.push_back(static_cast<uint8_t>(value.type));
        writeTypeDescription(output, description, depth + 1);
        std::vector<uint8_t> contents;
        for (const DataValue& child : value.children) {
            writeUntagged(contents, child, description, depth + 1);
        }
        writeBytesWithLength(output, contents.data(), contents.size());
    } else if (detail::isScalarType(value.type)) {
        output.push_back(static_cast<uint8_t>(value.type));
        writeScalarBody(output, value);
    } else {
        throw EncodeError("Неизвестный тег типа: " +
                          std::to_string(static_cast<int>(value.type)));
    }
}

}  // namespace encode_detail

// Кодирует значение в A-XDR. Длины пишутся в минимальной форме.
inline std::vector<uint8_t> encode(const DataValue& value) {
    std::vector<uint8_t> output;
    encode_detail::writeTagged(output, value, 0);
    return output;
}

// Помощники для сборки значений.
inline DataValue makeScalar(DataType type, Scalar scalar) {
    DataValue value;
    value.type = type;
    value.scalar = std::move(scalar);
    return value;
}

inline DataValue makeContainer(DataType type, std::vector<DataValue> children) {
    DataValue value;
    value.type = type;
    value.children = std::move(children);
    return value;
}

}  // namespace axdr

