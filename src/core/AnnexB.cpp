#include "AnnexB.h"

#include <QtEndian>

namespace floofy {

namespace {
constexpr QByteArrayView kStartCode("\0\0\1", 3); // zeros in front of it belong to it
}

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
