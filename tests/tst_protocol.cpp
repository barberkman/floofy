#include <QtTest>

#include "core/Protocol.h"

using namespace floofy;

class TestProtocol : public QObject
{
    Q_OBJECT

private:
    template <class T> static T roundTrip(const T &message)
    {
        const std::optional<Message> decoded = decode(encode(message));
        if (!decoded || !std::holds_alternative<T>(*decoded))
            return T{};
        return std::get<T>(*decoded);
    }

private slots:
    void everyMessageSurvivesARoundTrip()
    {
        const Hello hello = roundTrip(Hello{ Role::Slave, QString::fromUtf8("Büro PC"), 3840, 2160, 47601 });
        QCOMPARE(hello.role, quint8(Role::Slave));
        QCOMPARE(hello.name, QString::fromUtf8("Büro PC"));
        QCOMPARE(hello.width, 3840);
        QCOMPARE(hello.height, 2160);
        QCOMPARE(hello.bulkPort, quint16(47601));

        QCOMPARE(roundTrip(FrameRequest{ true }).keyFrame, true);
        const VideoFrame frame = roundTrip(VideoFrame{ true, 12345, "h264" });
        QCOMPARE(frame.keyFrame, true);
        QCOMPARE(frame.ageUs, 12345u);
        QCOMPARE(frame.data, QByteArray("h264"));
        const ScreenState state = roundTrip(ScreenState{ ScreenStatus::Protected, -1, 2, 3, 4, DisplayStatus::On });
        QCOMPARE(state.status, quint8(ScreenStatus::Protected));
        QCOMPARE(QRect(state.x, state.y, state.width, state.height), QRect(-1, 2, 3, 4));
        QCOMPARE(state.display, quint8(DisplayStatus::On));
        const ViewRequest view = roundTrip(ViewRequest{ ViewMode::FitBeside, 1320, 1062, 150, 144 });
        QCOMPARE(view.mode, quint8(ViewMode::FitBeside));
        QCOMPARE(QSize(view.width, view.height), QSize(1320, 1062));
        QCOMPARE(view.scale, quint16(150));
        QCOMPARE(view.refresh, quint16(144));
        const CursorShape cursor = roundTrip(CursorShape{ true, 5, 6, "png" });
        QCOMPARE(cursor.visible, true);
        QCOMPARE(cursor.hotX, 5);
        QCOMPARE(cursor.hotY, 6);
        QCOMPARE(cursor.png, QByteArray("png"));

        const Screen screen = roundTrip(Screen{ 1920, 1080 });
        QCOMPARE(screen.width, 1920);
        QCOMPARE(screen.height, 1080);

        QCOMPARE(roundTrip(Ping{ 123456789012345ull }).time, 123456789012345ull);

        const Pong pong = roundTrip(Pong{ 42, 7, 1500 });
        QCOMPARE(pong.time, 42ull);
        QCOMPARE(pong.lost, 7u);
        QCOMPARE(pong.worstDelayUs, 1500u);

        const Enter enter = roundTrip(Enter{ -5, 900, 77 });
        QCOMPARE(enter.x, -5);
        QCOMPARE(enter.y, 900);
        QCOMPARE(enter.seq, 77ull);

        QVERIFY(decode(encode(Leave{})).has_value());
        QVERIFY(std::holds_alternative<Leave>(*decode(encode(Leave{}))));

        const MouseButton button = roundTrip(MouseButton{ Button::X2, true, 10, 20, 99 });
        QCOMPARE(button.button, quint8(Button::X2));
        QCOMPARE(button.down, true);
        QCOMPARE(button.x, 10);
        QCOMPARE(button.y, 20);
        QCOMPARE(button.seq, 99ull);

        const MouseWheel wheel = roundTrip(MouseWheel{ -120, true, 1, 2, 3 });
        QCOMPARE(wheel.delta, qint16(-120));
        QCOMPARE(wheel.horizontal, true);
        QCOMPARE(wheel.seq, 3ull);

        const Key key = roundTrip(Key{ 0x1E, 0x41, true, false });
        QCOMPARE(key.scan, quint16(0x1E));
        QCOMPARE(key.vk, quint16(0x41));
        QCOMPARE(key.down, true);
        QCOMPARE(key.extended, false);

        const Clipboard clipboard = roundTrip(Clipboard{ ClipboardKind::Text, QByteArray("copied \0 text", 13) });
        QCOMPARE(clipboard.kind, quint8(ClipboardKind::Text));
        QCOMPARE(clipboard.data, QByteArray("copied \0 text", 13));

        const FileBegin begin = roundTrip(FileBegin{ 3, 5000000000ull, QString::fromUtf8("rapor şubat.pdf") });
        QCOMPARE(begin.id, 3u);
        QCOMPARE(begin.size, 5000000000ull);
        QCOMPARE(begin.name, QString::fromUtf8("rapor şubat.pdf"));

        const QByteArray chunk(256 * 1024, 'x');
        const FileChunk fileChunk = roundTrip(FileChunk{ 3, chunk });
        QCOMPARE(fileChunk.id, 3u);
        QCOMPARE(fileChunk.data, chunk);

        QCOMPARE(roundTrip(FileEnd{ 9 }).id, 9u);
        QCOMPARE(roundTrip(FileCancel{ 8 }).id, 8u);
        const FileResult result = roundTrip(FileResult{ 7, true });
        QCOMPARE(result.id, 7u);
        QCOMPARE(result.ok, true);
    }

    void syncMessagesSurviveARoundTrip()
    {
        const FileBegin begin = roundTrip(FileBegin{ 4, 12, "sub/notes.txt", "pair-1", 1700000000123ll });
        QCOMPARE(begin.name, QString("sub/notes.txt"));
        QCOMPARE(begin.pair, QString("pair-1"));
        QCOMPARE(begin.mtime, 1700000000123ll);

        const SyncPair first{ "pair-1", QString::fromUtf8("Belgeler"), false, true, true, "D:/Work", true };
        const SyncPair second{ "pair-2", "Photos", true, false, false, QString() };
        const SyncPairs pairs = roundTrip(SyncPairs{ { first, second } });
        QCOMPARE(pairs.pairs, QList<SyncPair>({ first, second }));
        QCOMPARE(pairs.pairs[0].deleteExtras, true);
        QCOMPARE(pairs.pairs[1].deleteExtras, false);
        QVERIFY(roundTrip(SyncPairs{}).pairs.isEmpty());

        const SyncStart start = roundTrip(SyncStart{ "pair-1", SyncFlag::Delete | SyncFlag::Confirmed });
        QCOMPARE(start.id, QString("pair-1"));
        QCOMPARE(start.flags, quint8(SyncFlag::Delete | SyncFlag::Confirmed));

        const SyncList list = roundTrip(SyncList{ "pair-1", SyncFlag::Delete,
                                                  { { "a.txt", 5000000000ull, -5 }, { QString::fromUtf8("alt/şubat.pdf"), 0, 99 } },
                                                  { "private" }, "E:/Copy" });
        QCOMPARE(list.id, QString("pair-1"));
        QCOMPARE(list.flags, quint8(SyncFlag::Delete));
        QCOMPARE(list.entries.size(), 2);
        QCOMPARE(list.entries[0].path, QString("a.txt"));
        QCOMPARE(list.entries[0].size, 5000000000ull);
        QCOMPARE(list.entries[0].mtime, -5ll);
        QCOMPARE(list.entries[1].path, QString::fromUtf8("alt/şubat.pdf"));
        QCOMPARE(list.entries[1].mtime, 99ll);
        QCOMPARE(list.unreadable, QStringList({ "private" }));
        QCOMPARE(list.destination, QString("E:/Copy"));

        const SyncNeed need = roundTrip(SyncNeed{ "pair-1", true, 3, 5, { "a.txt", "b/c.txt" } });
        QCOMPARE(need.id, QString("pair-1"));
        QCOMPARE(need.held, true);
        QCOMPARE(need.replaces, 3u);
        QCOMPARE(need.deletes, 5u);
        QCOMPARE(need.paths, QStringList({ "a.txt", "b/c.txt" }));

        QCOMPARE(roundTrip(SyncEnd{ "pair-1" }).id, QString("pair-1"));

        const SyncDone done = roundTrip(SyncDone{ "pair-1", 10, 2, 1, "The folder is missing" });
        QCOMPARE(done.id, QString("pair-1"));
        QCOMPARE(done.copied, 10u);
        QCOMPARE(done.deleted, 2u);
        QCOMPARE(done.failed, 1u);
        QCOMPARE(done.error, QString("The folder is missing"));
    }

    void aListThatClaimsMoreItemsThanItHoldsIsRejected()
    {
        QByteArray bytes = encode(SyncNeed{ "pair-1", false, 0, 0, { "a.txt" } });
        // The count sits right before the one path: four bytes of count, four of length, five of text.
        bytes[bytes.size() - 13] = char(0xff);
        bytes[bytes.size() - 10] = char(0x7f);
        QVERIFY(!decode(bytes).has_value());
    }

    void malformedMessagesAreRejected()
    {
        QVERIFY(!decode(QByteArray()).has_value());
        QVERIFY(!decode(QByteArray(1, '\0')).has_value());   // type 0
        QVERIFY(!decode(QByteArray(1, '\x7f')).has_value()); // unknown type

        QByteArray bytes = encode(Pong{ 1, 2, 3 });
        QVERIFY(!decode(bytes.left(bytes.size() - 1)).has_value()); // too short
        QVERIFY(!decode(bytes + 'x').has_value());                  // trailing byte

        // A byte array that claims more data than the message holds.
        QByteArray clipboard = encode(Clipboard{ ClipboardKind::Text, QByteArray("abc") });
        QVERIFY(!decode(clipboard.left(clipboard.size() - 2)).has_value());
    }

    void frameReaderReassemblesSplitFrames()
    {
        const QByteArray first = encode(Ping{ 1 });
        const QByteArray second = encode(FileChunk{ 1, QByteArray(1000, 'y') });
        const QByteArray stream = FrameReader::frame(first) + FrameReader::frame(second);

        FrameReader reader;
        QList<QByteArray> frames;
        for (char byte : stream) { // one byte at a time
            reader.append(QByteArray(1, byte));
            while (const auto frame = reader.next())
                frames.append(*frame);
        }
        QCOMPARE(frames.size(), 2);
        QCOMPARE(frames[0], first);
        QCOMPARE(frames[1], second);
        QVERIFY(!reader.failed());

        FrameReader bulk;
        bulk.append(stream); // both at once
        QCOMPARE(*bulk.next(), first);
        QCOMPARE(*bulk.next(), second);
        QVERIFY(!bulk.next().has_value());
    }

    void frameReaderRejectsOversizedFrames()
    {
        FrameReader reader;
        reader.append(QByteArray::fromHex("ffffffff") + QByteArray(100, 'z'));
        QVERIFY(!reader.next().has_value());
        QVERIFY(reader.failed());
    }
};

QTEST_APPLESS_MAIN(TestProtocol)
#include "tst_protocol.moc"
