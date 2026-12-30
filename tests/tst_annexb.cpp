#include <QtTest>

#include "core/AnnexB.h"

using namespace floofy;

class TestAnnexB : public QObject
{
    Q_OBJECT

private:
    static QByteArray hex(const char *text) { return QByteArray::fromHex(text); }

    static QList<QByteArray> split(const QByteArray &stream)
    {
        QList<QByteArray> units;
        for (const QByteArrayView unit : splitUnits(stream))
            units.append(unit.toByteArray());
        return units;
    }

private slots:
    void aStreamIsSplitAtItsStartCodes()
    {
        // Long and short start codes, as encoders mix them.
        QCOMPARE(split(hex("00000001 67640033 00000001 68ee3c80 000001 6588840a 000001 65aabb")),
                 QList<QByteArray>({ hex("67640033"), hex("68ee3c80"), hex("6588840a"), hex("65aabb") }));
        QCOMPARE(split(hex("000001 41 9a")), QList<QByteArray>({ hex("419a") }));
    }

    void whatIsNoUnitIsLeftOut()
    {
        QVERIFY(split(QByteArray()).isEmpty());
        QVERIFY(split(hex("67640033")).isEmpty()); // no start code
        QVERIFY(split(hex("000001")).isEmpty());
        QCOMPARE(split(hex("ffff 000001 000001 419a")), QList<QByteArray>({ hex("419a") }));
        // Padding behind a unit is not part of it.
        QCOMPARE(split(hex("000001 419a 000000 000001 419b 0000")), QList<QByteArray>({ hex("419a"), hex("419b") }));
    }

    void theTypeIsInTheFirstByte()
    {
        QCOMPARE(unitType(hex("67640033")), quint8(NalType::SequenceParameters));
        QCOMPARE(unitType(hex("27640033")), quint8(NalType::SequenceParameters)); // another importance
        QCOMPARE(unitType(hex("68ee")), quint8(NalType::PictureParameters));
        QCOMPARE(unitType(hex("6588")), quint8(NalType::KeyPicture));
        QCOMPARE(unitType(hex("419a")), quint8(NalType::Picture));
        QCOMPARE(unitType(QByteArrayView()), quint8(0));
    }

    void lengthsAndStartCodesHoldTheSameUnits()
    {
        const QList<QByteArray> units = { hex("67640033"), QByteArray(70000, 'x'), hex("41") };
        QByteArray data;
        for (const QByteArray &unit : units)
            appendWithLength(data, unit);
        QCOMPARE(data.left(8), hex("00000004 67640033"));

        const std::optional<QByteArray> stream = toStream(data, 4);
        QVERIFY(stream);
        QCOMPARE(stream->left(8), hex("00000001 67640033"));
        QCOMPARE(split(*stream), units);
        QCOMPARE(toStream(hex("0002 419a 0001 42"), 2), hex("00000001 419a 00000001 42"));
    }

    void lengthsThatDoNotAddUpAreRefused()
    {
        QVERIFY(!toStream(hex("00000005 67640033"), 4));
        QVERIFY(!toStream(hex("00000002 419a 0000"), 4));
        QVERIFY(!toStream(hex("ffffffff 41"), 4));
        QCOMPARE(toStream(QByteArrayView(), 4), QByteArray());
    }
};

QTEST_GUILESS_MAIN(TestAnnexB)
#include "tst_annexb.moc"
