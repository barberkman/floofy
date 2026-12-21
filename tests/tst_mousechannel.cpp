#include <QtTest>

#include "core/MouseChannel.h"

using namespace floofy;

class TestMouseChannel : public QObject
{
    Q_OBJECT

private:
    SecretKey m_key = deriveKey("mouse");

private slots:
    void packetsSurviveARoundTrip()
    {
        MouseSealer sealer;
        MouseOpener opener;
        sealer.setKey(m_key);
        opener.setKey(m_key);

        MousePacket out;
        QVERIFY(opener.open(sealer.seal({ MousePacket::Move, -12, 3456, 987654321ull }), out));
        QCOMPARE(out.type, quint8(MousePacket::Move));
        QCOMPARE(out.x, -12);
        QCOMPARE(out.y, 3456);
        QCOMPARE(out.sendTimeUs, 987654321ull);
        QCOMPARE(sealer.lastSeq(), 1ull);

        QVERIFY(opener.open(sealer.seal({ MousePacket::Probe, 0, 0, 5 }), out));
        QCOMPARE(out.type, quint8(MousePacket::Probe));
        QCOMPARE(sealer.lastSeq(), 2ull);
        QCOMPARE(opener.lost(), 0ull);
    }

    void oldDuplicatedAndReplayedPacketsAreDropped()
    {
        MouseSealer sealer;
        MouseOpener opener;
        sealer.setKey(m_key);
        opener.setKey(m_key);

        const QByteArray one = sealer.seal({ MousePacket::Move, 1, 1, 0 });
        const QByteArray two = sealer.seal({ MousePacket::Move, 2, 2, 0 });
        const QByteArray three = sealer.seal({ MousePacket::Move, 3, 3, 0 });

        MousePacket out;
        QVERIFY(opener.open(one, out));
        QVERIFY(opener.open(three, out)); // two was overtaken
        QCOMPARE(out.x, 3);
        QVERIFY(!opener.open(two, out));   // late
        QVERIFY(!opener.open(three, out)); // replayed
        QVERIFY(!opener.open(one, out));
        QCOMPARE(opener.lost(), 1ull);
    }

    void tamperedOrForeignPacketsAreRejected()
    {
        MouseSealer sealer;
        MouseOpener opener;
        sealer.setKey(m_key);
        opener.setKey(m_key);

        MousePacket out;
        QByteArray tampered = sealer.seal({ MousePacket::Move, 1, 1, 0 });
        tampered[12] = char(tampered[12] ^ 0x40);
        QVERIFY(!opener.open(tampered, out));

        // Changing only the sequence number must not turn an old packet into a new one.
        QByteArray renumbered = sealer.seal({ MousePacket::Move, 1, 1, 0 });
        renumbered[0] = char(renumbered[0] + 50);
        QVERIFY(!opener.open(renumbered, out));

        MouseSealer stranger;
        stranger.setKey(deriveKey("someone else"));
        QVERIFY(!opener.open(stranger.seal({ MousePacket::Move, 1, 1, 0 }), out));

        QVERIFY(!opener.open(QByteArray(10, 'a'), out));
        QVERIFY(!opener.open(QByteArray(), out));
    }

    void tcpEventsMakeOlderMovesStale()
    {
        MouseSealer sealer;
        MouseOpener opener;
        sealer.setKey(m_key);
        opener.setKey(m_key);

        const QByteArray one = sealer.seal({ MousePacket::Move, 1, 1, 0 });
        const QByteArray two = sealer.seal({ MousePacket::Move, 2, 2, 0 });
        opener.advanceTo(sealer.lastSeq()); // a click arrived first, carrying seq 2

        MousePacket out;
        QVERIFY(!opener.open(one, out));
        QVERIFY(!opener.open(two, out));
        QVERIFY(opener.open(sealer.seal({ MousePacket::Move, 3, 3, 0 }), out));
        QCOMPARE(out.x, 3);

        opener.advanceTo(1); // never moves backwards
        QVERIFY(!opener.open(two, out));
    }

    void aNewKeyRestartsTheSequence()
    {
        MouseSealer sealer;
        MouseOpener opener;
        sealer.setKey(m_key);
        opener.setKey(m_key);
        MousePacket out;
        QVERIFY(opener.open(sealer.seal({}), out));
        QVERIFY(opener.open(sealer.seal({}), out));

        const SecretKey next = deriveKey("next session");
        sealer.setKey(next);
        opener.setKey(next);
        QCOMPARE(sealer.lastSeq(), 0ull);
        QVERIFY(opener.open(sealer.seal({}), out));
        QCOMPARE(opener.lost(), 0ull);
    }
};

QTEST_APPLESS_MAIN(TestMouseChannel)
#include "tst_mousechannel.moc"
