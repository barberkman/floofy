#include <QtTest>

#include "core/SecureChannel.h"

using namespace floofy;

class TestSecureChannel : public QObject
{
    Q_OBJECT

private:
    // Runs the handshake between a client and a server end.
    static bool connectEnds(SecureChannel &client, SecureChannel &server)
    {
        return client.setPeerPublicKey(server.publicKey())
            && server.setPeerPublicKey(client.publicKey())
            && server.startReceiving(client.startSending())
            && client.startReceiving(server.startSending());
    }

private slots:
    void sameKeyTalksBothWays()
    {
        const SecretKey key = deriveKey("correct horse");
        SecureChannel client(true, key);
        SecureChannel server(false, key);
        QVERIFY(connectEnds(client, server));

        QByteArray plain;
        for (const QByteArray &message : { QByteArray("first"), QByteArray(), QByteArray(100000, 'q') }) {
            const QByteArray cipher = client.encrypt(message);
            QVERIFY(cipher != message);
            QVERIFY(server.decrypt(cipher, plain));
            QCOMPARE(plain, message);
        }
        QVERIFY(client.decrypt(server.encrypt("reply"), plain));
        QCOMPARE(plain, QByteArray("reply"));
    }

    void differentKeysFailOnTheFirstMessage()
    {
        SecureChannel client(true, deriveKey("one passphrase"));
        SecureChannel server(false, deriveKey("another passphrase"));
        QVERIFY(connectEnds(client, server)); // the handshake itself cannot tell

        QByteArray plain;
        QVERIFY(!server.decrypt(client.encrypt("hello"), plain));
        QVERIFY(!client.decrypt(server.encrypt("hello"), plain));
    }

    void tamperedOrReorderedMessagesFail()
    {
        const SecretKey key = deriveKey("k");
        SecureChannel client(true, key);
        SecureChannel server(false, key);
        QVERIFY(connectEnds(client, server));

        QByteArray plain;
        QByteArray cipher = client.encrypt("pay 10");
        cipher[3] = char(cipher[3] ^ 1);
        QVERIFY(!server.decrypt(cipher, plain));

        SecureChannel client2(true, key);
        SecureChannel server2(false, key);
        QVERIFY(connectEnds(client2, server2));
        const QByteArray first = client2.encrypt("first");
        const QByteArray second = client2.encrypt("second");
        QVERIFY(!server2.decrypt(second, plain)); // out of order
        QVERIFY(!server2.decrypt(QByteArray("short"), plain));
    }

    void udpKeysMatchPerDirectionAndDifferPerSession()
    {
        const SecretKey key = deriveKey("k");
        SecureChannel client(true, key);
        SecureChannel server(false, key);
        QVERIFY(connectEnds(client, server));
        QCOMPARE(client.udpSendKey(), server.udpReceiveKey());
        QCOMPARE(server.udpSendKey(), client.udpReceiveKey());
        QVERIFY(client.udpSendKey() != client.udpReceiveKey());

        SecureChannel client2(true, key);
        SecureChannel server2(false, key);
        QVERIFY(connectEnds(client2, server2));
        QVERIFY(client2.udpSendKey() != client.udpSendKey());
    }

    void deriveKeyIsStable()
    {
        QCOMPARE(deriveKey("same"), deriveKey("same"));
        QVERIFY(deriveKey("same") != deriveKey("other"));
        QCOMPARE(bulkKey(deriveKey("same")), bulkKey(deriveKey("same")));
        QVERIFY(bulkKey(deriveKey("same")) != deriveKey("same"));
        QVERIFY(bulkKey(deriveKey("same")) != bulkKey(deriveKey("other")));
    }

    void badHandshakeInputIsRejected()
    {
        SecureChannel client(true, deriveKey("k"));
        QVERIFY(!client.setPeerPublicKey(QByteArray(5, 'a')));
        QVERIFY(!client.startReceiving(QByteArray(3, 'a')));
    }
};

QTEST_APPLESS_MAIN(TestSecureChannel)
#include "tst_securechannel.moc"
