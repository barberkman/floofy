#include <QtTest>

#include "platform/mac/KeyCodes.h"

#include <Carbon/Carbon.h>

using namespace KeyCodes;

class TestKeyCodes : public QObject
{
    Q_OBJECT

private:
    static bool is(quint16 mac, int scan, int vk, bool extended)
    {
        const std::optional<WindowsKey> key = toWindows(mac);
        return key && key->scan == scan && key->vk == vk && key->extended == extended;
    }

private slots:
    void everyKeyComesBackAsItself()
    {
        int known = 0;
        for (quint16 mac = 0; mac < 0x80; ++mac) {
            const std::optional<WindowsKey> key = toWindows(mac);
            if (!key)
                continue;
            ++known;
            QCOMPARE(toMac(key->scan, key->vk, key->extended), mac);
        }
        QVERIFY(known > 100);
    }

    void commandIsCtrl()
    {
        QVERIFY(is(kVK_Command, 0x1D, 0xA2, false));
        QVERIFY(is(kVK_RightCommand, 0x1D, 0xA3, true));
        QVERIFY(is(kVK_Control, 0x5B, 0x5B, true));
        QVERIFY(is(kVK_Option, 0x38, 0xA4, false));
        QVERIFY(is(kVK_RightOption, 0x38, 0xA5, true)); // AltGr
        QVERIFY(is(kVK_ANSI_C, 0x2E, 'C', false));
    }

    // As the hook on a Windows PC reports them.
    void whatWindowsReportsIsUnderstood_data()
    {
        QTest::addColumn<int>("scan");
        QTest::addColumn<int>("vk");
        QTest::addColumn<bool>("extended");
        QTest::addColumn<int>("mac");
        QTest::newRow("right Shift") << 0x36 << 0xA1 << true << int(kVK_RightShift);
        QTest::newRow("Num Lock") << 0x45 << 0x90 << true << int(kVK_ANSI_KeypadClear);
        QTest::newRow("Pause") << 0x45 << 0x13 << false << int(kVK_F15);
        QTest::newRow("Print Screen") << 0x37 << 0x2C << true << int(kVK_F13);
        QTest::newRow("7 of the keypad, Num Lock on") << 0x47 << 0x67 << false << int(kVK_ANSI_Keypad7);
        QTest::newRow("7 of the keypad, Num Lock off") << 0x47 << 0x24 << false << int(kVK_ANSI_Keypad7);
        QTest::newRow("Home") << 0x47 << 0x24 << true << int(kVK_Home);
        QTest::newRow("Enter of the keypad") << 0x1C << 0x0D << true << int(kVK_ANSI_KeypadEnter);
        // On another layout, the same place has another virtual-key code.
        QTest::newRow("Z of a German keyboard") << 0x15 << int('Z') << false << int(kVK_ANSI_Y);
        QTest::newRow("no scancode") << 0 << 0x25 << true << int(kVK_LeftArrow);
    }

    void whatWindowsReportsIsUnderstood()
    {
        QFETCH(int, scan);
        QFETCH(int, vk);
        QFETCH(bool, extended);
        QFETCH(int, mac);
        QCOMPARE(toMac(scan, vk, extended), quint16(mac));
    }

    void otherKeysAreNotMadeUp()
    {
        QVERIFY(!toWindows(kVK_Function));
        QVERIFY(!toMac(0x20, 0xAD, true)); // mute
        QVERIFY(!toMac(0, 0xAD, true));
    }

    void isoKeyboardsHaveTwoKeysSwapped()
    {
        QCOMPARE(swapForIso(kVK_ISO_Section), quint16(kVK_ANSI_Grave));
        QCOMPARE(swapForIso(kVK_ANSI_Grave), quint16(kVK_ISO_Section));
        QCOMPARE(swapForIso(kVK_ANSI_A), quint16(kVK_ANSI_A));
    }
};

QTEST_GUILESS_MAIN(TestKeyCodes)
#include "tst_keycodes.moc"
