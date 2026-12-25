#pragma once

#include <QByteArray>
#include <QString>

#include <array>
#include <memory>

namespace floofy {

using SecretKey = std::array<unsigned char, 32>;

// Turns the typed passphrase into a key (Argon2id, takes roughly 0.1 s). The same passphrase
// gives the same key on every PC.
SecretKey deriveKey(const QString &passphrase);
// The key of the bulk connection. It follows from the main key but does not reveal it, so whoever
// handles clipboard and files cannot take control of the PC with it.
SecretKey bulkKey(const SecretKey &key);

// Encryption for one TCP connection. Each side:
//   1. sends publicKey(), 2. gets the peer's and calls setPeerPublicKey(),
//   3. sends startSending(), 4. passes the peer's to startReceiving(),
// then encrypt()/decrypt() whole messages, in order. Both sides must hold the same passphrase
// key; with different keys the first decrypt() fails.
class SecureChannel
{
public:
    static constexpr int kPublicKeySize = 32;
    static constexpr int kHeaderSize = 24;

    // client: the side that opened the connection.
    SecureChannel(bool client, const SecretKey &passphraseKey);
    ~SecureChannel();

    QByteArray publicKey() const;
    bool setPeerPublicKey(const QByteArray &peerKey);
    QByteArray startSending();
    bool startReceiving(const QByteArray &header);

    QByteArray encrypt(const QByteArray &plain);
    bool decrypt(const QByteArray &cipher, QByteArray &plain);

    // Keys for the UDP mouse datagrams of this session, one per direction.
    SecretKey udpSendKey() const;
    SecretKey udpReceiveKey() const;

private:
    struct Private;
    std::unique_ptr<Private> d; // keeps sodium.h out of this header
};

} // namespace floofy
