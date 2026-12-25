#include "SecureChannel.h"

#include <sodium.h>

namespace floofy {

namespace {

void initSodium()
{
    static const int result = sodium_init();
    if (result < 0)
        qFatal("libsodium failed to initialise");
}

SecretKey udpKey(const unsigned char *sessionKey)
{
    SecretKey key;
    crypto_kdf_derive_from_key(key.data(), key.size(), 1, "floofyud", sessionKey);
    return key;
}

} // namespace

SecretKey deriveKey(const QString &passphrase)
{
    initSodium();
    // A fixed salt: the key must come out the same on every PC from the passphrase alone.
    static const unsigned char salt[crypto_pwhash_SALTBYTES] = "floofy-key-salt";
    const QByteArray utf8 = passphrase.toUtf8();
    SecretKey key;
    if (crypto_pwhash(key.data(), key.size(), utf8.constData(), utf8.size(), salt,
                      crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE,
                      crypto_pwhash_ALG_ARGON2ID13) != 0)
        qFatal("Out of memory while deriving the key");
    return key;
}

SecretKey bulkKey(const SecretKey &key)
{
    initSodium();
    SecretKey derived;
    crypto_kdf_derive_from_key(derived.data(), derived.size(), 1, "floofybk", key.data());
    return derived;
}

struct SecureChannel::Private
{
    bool client = false;
    SecretKey passphraseKey{};
    unsigned char publicKey[crypto_kx_PUBLICKEYBYTES];
    unsigned char secretKey[crypto_kx_SECRETKEYBYTES];
    unsigned char receiveKey[crypto_kx_SESSIONKEYBYTES];
    unsigned char sendKey[crypto_kx_SESSIONKEYBYTES];
    crypto_secretstream_xchacha20poly1305_state sendState;
    crypto_secretstream_xchacha20poly1305_state receiveState;
};

SecureChannel::SecureChannel(bool client, const SecretKey &passphraseKey)
    : d(new Private)
{
    initSodium();
    d->client = client;
    d->passphraseKey = passphraseKey;
    crypto_kx_keypair(d->publicKey, d->secretKey);
}

SecureChannel::~SecureChannel()
{
    sodium_memzero(d.get(), sizeof(Private));
}

QByteArray SecureChannel::publicKey() const
{
    return QByteArray(reinterpret_cast<const char *>(d->publicKey), sizeof d->publicKey);
}

// Fresh keys per connection from the X25519 exchange, then mixed with the passphrase key
// (keyed BLAKE2b), so only a peer that knows the passphrase ends up with matching keys.
bool SecureChannel::setPeerPublicKey(const QByteArray &peerKey)
{
    if (peerKey.size() != kPublicKeySize)
        return false;
    const auto *peer = reinterpret_cast<const unsigned char *>(peerKey.constData());
    unsigned char receive[crypto_kx_SESSIONKEYBYTES];
    unsigned char send[crypto_kx_SESSIONKEYBYTES];
    const int result = d->client
        ? crypto_kx_client_session_keys(receive, send, d->publicKey, d->secretKey, peer)
        : crypto_kx_server_session_keys(receive, send, d->publicKey, d->secretKey, peer);
    if (result != 0)
        return false;
    crypto_generichash(d->receiveKey, sizeof d->receiveKey, receive, sizeof receive,
                       d->passphraseKey.data(), d->passphraseKey.size());
    crypto_generichash(d->sendKey, sizeof d->sendKey, send, sizeof send,
                       d->passphraseKey.data(), d->passphraseKey.size());
    return true;
}

QByteArray SecureChannel::startSending()
{
    QByteArray header(crypto_secretstream_xchacha20poly1305_HEADERBYTES, Qt::Uninitialized);
    crypto_secretstream_xchacha20poly1305_init_push(
        &d->sendState, reinterpret_cast<unsigned char *>(header.data()), d->sendKey);
    return header;
}

bool SecureChannel::startReceiving(const QByteArray &header)
{
    if (header.size() != kHeaderSize)
        return false;
    return crypto_secretstream_xchacha20poly1305_init_pull(
               &d->receiveState, reinterpret_cast<const unsigned char *>(header.constData()), d->receiveKey) == 0;
}

QByteArray SecureChannel::encrypt(const QByteArray &plain)
{
    QByteArray cipher(plain.size() + crypto_secretstream_xchacha20poly1305_ABYTES, Qt::Uninitialized);
    crypto_secretstream_xchacha20poly1305_push(
        &d->sendState, reinterpret_cast<unsigned char *>(cipher.data()), nullptr,
        reinterpret_cast<const unsigned char *>(plain.constData()), plain.size(), nullptr, 0, 0);
    return cipher;
}

bool SecureChannel::decrypt(const QByteArray &cipher, QByteArray &plain)
{
    if (cipher.size() < int(crypto_secretstream_xchacha20poly1305_ABYTES))
        return false;
    plain.resize(cipher.size() - crypto_secretstream_xchacha20poly1305_ABYTES);
    unsigned char tag = 0;
    return crypto_secretstream_xchacha20poly1305_pull(
               &d->receiveState, reinterpret_cast<unsigned char *>(plain.data()), nullptr, &tag,
               reinterpret_cast<const unsigned char *>(cipher.constData()), cipher.size(), nullptr, 0) == 0;
}

SecretKey SecureChannel::udpSendKey() const
{
    return udpKey(d->sendKey);
}

SecretKey SecureChannel::udpReceiveKey() const
{
    return udpKey(d->receiveKey);
}

} // namespace floofy
