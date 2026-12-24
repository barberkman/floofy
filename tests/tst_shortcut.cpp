#include <QtTest>

#include "core/Shortcut.h"

using namespace floofy;

class TestShortcut : public QObject
{
    Q_OBJECT

private slots:
    void readsKeyAndModifiers()
    {
        const auto shortcut = Shortcut::parse("Ctrl+Alt+F10");
        QVERIFY(shortcut);
        QCOMPARE(shortcut->vk, quint32(0x79)); // VK_F10
        QVERIFY(shortcut->ctrl);
        QVERIFY(shortcut->alt);
        QVERIFY(!shortcut->shift);
        QVERIFY(!shortcut->win);

        const auto other = Shortcut::parse("Meta+Shift+M");
        QVERIFY(other);
        QCOMPARE(other->vk, quint32('M'));
        QVERIFY(other->win);
        QVERIFY(other->shift);
        QVERIFY(!other->ctrl);

        QCOMPARE(Shortcut::parse("Alt+1")->vk, quint32('1'));
        QCOMPARE(Shortcut::parse("Ctrl+F24")->vk, quint32(0x87)); // VK_F24
    }

    void rejectsWhatCannotBeAShortcut_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << "";
        QTest::newRow("no modifier") << "F10";
        QTest::newRow("only Shift") << "Shift+A";
        QTest::newRow("other key") << "Ctrl+Space";
        QTest::newRow("beyond F24") << "Ctrl+F25";
        QTest::newRow("numeric keypad") << "Ctrl+Num+1";
        QTest::newRow("two in a row") << "Ctrl+K, Ctrl+C";
    }
    void rejectsWhatCannotBeAShortcut()
    {
        QFETCH(QString, text);
        QVERIFY(!Shortcut::parse(text));
    }
};

QTEST_APPLESS_MAIN(TestShortcut)
#include "tst_shortcut.moc"
