#include "AnnexB.h"

#include <QtEndian>

namespace floofy {

namespace {

constexpr QByteArrayView kStartCode("\0\0\1", 3); // zeros in front of it belong to it

// Inside a unit, two zeros are always followed by a 3 where a start code could be seen otherwise.
QByteArray withoutEscapes(QByteArrayView unit)
{
    QByteArray bytes;
    int zeros = 0;
    for (const char c : unit) {
        if (zeros >= 2 && c == 3) {
            zeros = 0;
            continue;
        }
        zeros = c == 0 ? zeros + 1 : 0;
        bytes.append(c);
    }
    return bytes;
}

QByteArray withEscapes(const QByteArray &bytes)
{
    QByteArray unit;
    int zeros = 0;
    for (const char c : bytes) {
        if (zeros >= 2 && quint8(c) <= 3) {
            unit.append(char(3));
            zeros = 0;
        }
        zeros = c == 0 ? zeros + 1 : 0;
        unit.append(c);
    }
    return unit;
}

class BitReader
{
public:
    explicit BitReader(const QByteArray &bytes) : m_bytes(bytes) {}

    qsizetype position() const { return m_position; }
    bool failed() const { return m_position > m_bytes.size() * 8; }

    quint32 bits(int count)
    {
        quint32 value = 0;
        for (; count > 0; --count, ++m_position)
            value = value << 1 | (m_position < m_bytes.size() * 8 ? quint8(m_bytes[m_position / 8]) >> (7 - m_position % 8) & 1 : 0);
        return value;
    }
    // A number of the standard's kind that has as many bits as it needs.
    quint32 number()
    {
        int zeros = 0;
        while (zeros < 32 && !failed() && bits(1) == 0)
            ++zeros;
        return (1u << qMin(zeros, 31)) - 1 + bits(qMin(zeros, 31));
    }

private:
    const QByteArray m_bytes;
    qsizetype m_position = 0;
};

class BitWriter
{
public:
    void bits(quint32 value, int count)
    {
        for (int i = count - 1; i >= 0; --i, ++m_position) {
            if (m_position % 8 == 0)
                m_bytes.append('\0');
            m_bytes.back() = char(quint8(m_bytes.back()) | (value >> i & 1) << (7 - m_position % 8));
        }
    }
    void number(quint32 value)
    {
        int length = 0;
        while ((value + 1) >> (length + 1))
            ++length;
        bits(0, length);
        bits(value + 1, length + 1);
    }
    const QByteArray &bytes() const { return m_bytes; }

private:
    QByteArray m_bytes;
    qsizetype m_position = 0;
};

void skipBufferParameters(BitReader &reader) // hrd_parameters()
{
    const quint32 count = reader.number() + 1;
    reader.bits(8);
    for (quint32 i = 0; i < count && !reader.failed(); ++i) {
        reader.number();
        reader.number();
        reader.bits(1);
    }
    reader.bits(20);
}

} // namespace

QList<QByteArrayView> splitUnits(QByteArrayView stream)
{
    QList<QByteArrayView> units;
    qsizetype code = stream.indexOf(kStartCode);
    while (code >= 0) {
        const qsizetype begin = code + kStartCode.size();
        code = stream.indexOf(kStartCode, begin);
        qsizetype end = code >= 0 ? code : stream.size();
        while (end > begin && stream[end - 1] == '\0')
            --end; // no unit ends with a zero
        if (end > begin)
            units.append(stream.sliced(begin, end - begin));
    }
    return units;
}

quint8 unitType(QByteArrayView unit)
{
    return unit.isEmpty() ? 0 : quint8(unit[0]) & 0x1f;
}

void appendWithStartCode(QByteArray &stream, QByteArrayView unit)
{
    stream.append('\0').append(kStartCode).append(unit);
}

void appendWithLength(QByteArray &data, QByteArrayView unit)
{
    char length[4];
    qToBigEndian(quint32(unit.size()), length);
    data.append(length, sizeof(length)).append(unit);
}

// The names are those of the standard, ITU-T H.264, 7.3.2.1.1 and E.1.1.
QByteArray withoutReordering(QByteArrayView sequenceParameters)
{
    const QByteArray unchanged = sequenceParameters.toByteArray();
    const QByteArray bytes = withoutEscapes(sequenceParameters);
    BitReader reader(bytes);
    reader.bits(8);
    const quint32 profile = reader.bits(8);
    reader.bits(16); // constraints, level
    reader.number(); // seq_parameter_set_id
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244) {
        if (reader.number() == 3) // chroma_format_idc
            reader.bits(1);
        reader.number(); // bit depths
        reader.number();
        reader.bits(1);
        if (reader.bits(1)) // seq_scaling_matrix_present_flag
            return unchanged; // no encoder here uses that
    }
    reader.number(); // log2_max_frame_num_minus4
    const quint32 orderType = reader.number(); // pic_order_cnt_type
    if (orderType == 0)
        reader.number();
    else if (orderType != 2)
        return unchanged;
    const quint32 references = reader.number(); // max_num_ref_frames
    reader.bits(1);
    reader.number(); // width, height
    reader.number();
    if (!reader.bits(1)) // frame_mbs_only_flag
        reader.bits(1);
    reader.bits(1);
    if (reader.bits(1)) { // frame_cropping_flag
        for (int i = 0; i < 4; ++i)
            reader.number();
    }

    qsizetype keep = reader.position(); // up to here everything stays
    const bool usability = reader.bits(1); // vui_parameters_present_flag
    if (usability) {
        if (reader.bits(1) && reader.bits(8) == 255) // aspect_ratio_info_present_flag, aspect_ratio_idc
            reader.bits(32);
        if (reader.bits(1)) // overscan_info_present_flag
            reader.bits(1);
        if (reader.bits(1)) { // video_signal_type_present_flag
            reader.bits(4);
            if (reader.bits(1)) // colour_description_present_flag
                reader.bits(24);
        }
        if (reader.bits(1)) { // chroma_loc_info_present_flag
            reader.number();
            reader.number();
        }
        if (reader.bits(1)) { // timing_info_present_flag
            reader.bits(32);
            reader.bits(32);
            reader.bits(1);
        }
        const bool nal = reader.bits(1); // nal_hrd_parameters_present_flag
        if (nal)
            skipBufferParameters(reader);
        const bool vcl = reader.bits(1); // vcl_hrd_parameters_present_flag
        if (vcl)
            skipBufferParameters(reader);
        if (nal || vcl)
            reader.bits(1);
        reader.bits(1); // pic_struct_present_flag
        keep = reader.position();
    }
    if (reader.failed())
        return unchanged;

    BitWriter writer;
    BitReader copy(bytes);
    while (copy.position() < keep)
        writer.bits(copy.bits(1), 1);
    if (!usability)
        writer.bits(0x100, 9); // vui_parameters_present_flag, and none of the eight things in there
    writer.bits(1, 1);         // bitstream_restriction_flag
    writer.bits(1, 1);         // motion_vectors_over_pic_boundaries_flag
    writer.number(0);          // no limits for the size of a picture and its parts
    writer.number(0);
    writer.number(16);
    writer.number(16);
    writer.number(0);                            // max_num_reorder_frames
    writer.number(qMax<quint32>(references, 1)); // max_dec_frame_buffering
    writer.bits(1, 1); // the end; the rest of the byte is zeros
    return withEscapes(writer.bytes());
}

std::optional<QByteArray> toStream(QByteArrayView data, int lengthSize)
{
    QByteArray stream;
    stream.reserve(data.size() + 16);
    while (!data.isEmpty()) {
        if (data.size() < lengthSize)
            return std::nullopt;
        qsizetype length = 0;
        for (int i = 0; i < lengthSize; ++i)
            length = length << 8 | quint8(data[i]);
        if (length > data.size() - lengthSize)
            return std::nullopt;
        appendWithStartCode(stream, data.sliced(lengthSize, length));
        data = data.sliced(lengthSize + length);
    }
    return stream;
}

} // namespace floofy
