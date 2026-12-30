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

    // What ffmpeg has confirmed: only the last part of each differs, which says that nothing is
    // reordered.
    void sequenceParametersCanSayThatNothingIsReordered_data()
    {
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QByteArray>("after");
        QTest::newRow("Apple's hardware, which does not say") << hex("27640029ac52301e0089f97016a040404615af7be020")
                                                              << hex("27640029ac52301e0089f97016a040404615af7be078442370");
        QTest::newRow("x264, Baseline, with escapes") << hex("6742c02ad900780227e5c05a810102a0000003002000000f11e30649")
                                                      << hex("6742c02ad900780227e5c05a810102a0000003002000000f11e1108c90");
        QTest::newRow("a cropped size") << hex("6764002aacb200b8043f113602d4080815000003000100000300788f183248")
                                        << hex("6764002aacb200b8043f113602d4080815000003000100000300788f08846480");
        QTest::newRow("with buffer parameters") << hex("6764001facd9405005bb016d6e00000300020000030078c08000112a8800022551498600f1831960")
                                                << hex("6764001facd9405005bb016d6e00000300020000030078c08000112a8800022551498600f0884658");
    }

    void sequenceParametersCanSayThatNothingIsReordered()
    {
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, after);
        QCOMPARE(withoutReordering(before).toHex(), after.toHex());
        QCOMPARE(withoutReordering(after).toHex(), after.toHex());
        // Cut off anywhere, they stay as they are, or at least nothing breaks.
        for (qsizetype length = 0; length < 12; ++length)
            QCOMPARE(withoutReordering(before.left(length)).toHex(), before.left(length).toHex());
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
