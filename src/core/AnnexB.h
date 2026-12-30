#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>

#include <optional>

// H.264 travels as a byte stream (Annex B of the standard): every unit follows a start code. Apple's
// encoder and decoder have the length of a unit in front of it instead.
namespace floofy {

namespace NalType {
enum : quint8 { Picture = 1, KeyPicture = 5, SequenceParameters = 7, PictureParameters = 8 };
}

// The units of a stream, without their start codes. They point into the stream.
QList<QByteArrayView> splitUnits(QByteArrayView stream);
quint8 unitType(QByteArrayView unit); // a NalType, or another number of the standard; 0: none

void appendWithStartCode(QByteArray &stream, QByteArrayView unit);
void appendWithLength(QByteArray &data, QByteArrayView unit); // four bytes, the highest first
// The sequence parameters with the word that pictures come in the order they are shown in. Without it
// a decoder may keep some back to see whether an earlier one is still to come. They come back as they
// were when they cannot be read.
QByteArray withoutReordering(QByteArrayView sequenceParameters);

// Units with lengths of that many bytes, as a stream. nullopt when the lengths do not add up.
std::optional<QByteArray> toStream(QByteArrayView data, int lengthSize);

} // namespace floofy
