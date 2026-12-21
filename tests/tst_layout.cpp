#include <QtTest>

#include "core/Layout.h"

using namespace floofy;

class TestLayout : public QObject
{
    Q_OBJECT

private:
    const QRect m_monitor{ 0, 0, 1920, 1080 };
    const QSize m_slave{ 1920, 1080 };

private slots:
    void lookups()
    {
        Layout layout;
        layout.monitors = { m_monitor, QRect(1920, 0, 1280, 1024) };
        layout.slaves = { { 7, QRect(-1920, 0, 1920, 1080) } };

        QCOMPARE(layout.monitorAt(QPoint(0, 0)), 0);
        QCOMPARE(layout.monitorAt(QPoint(1919, 1079)), 0);
        QCOMPARE(layout.monitorAt(QPoint(1920, 500)), 1);
        QCOMPARE(layout.monitorAt(QPoint(1920, 1050)), -1); // below the shorter monitor
        QCOMPARE(layout.slaveAt(QPoint(-1, 10))->id, 7);
        QVERIFY(!layout.slaveAt(QPoint(0, 10)));
        QCOMPARE(layout.slave(7)->rect.x(), -1920);
        QVERIFY(!layout.slave(8));
    }

    void dropsLandFlushAgainstTheNearestEdge()
    {
        const QList<QRect> others{ m_monitor };
        // Dropped overlapping the right part of the monitor: goes to its right, lined up.
        QCOMPARE(snapToEdge(m_slave, QPoint(1500, 30), others), QPoint(1920, 0));
        QCOMPARE(snapToEdge(m_slave, QPoint(-1700, -20), others), QPoint(-1920, 0));
        QCOMPARE(snapToEdge(m_slave, QPoint(40, 900), others), QPoint(0, 1080));
        QCOMPARE(snapToEdge(m_slave, QPoint(-30, -900), others), QPoint(0, -1080));
        // Far from lined up: keeps the offset along the edge.
        QCOMPARE(snapToEdge(m_slave, QPoint(2100, 400), others), QPoint(1920, 400));
    }

    void screensAlwaysShareEnoughOfTheEdge()
    {
        // Dropped at a corner, diagonal to the monitor: pulled along until 200 px are shared.
        const QPoint corner = snapToEdge(m_slave, QPoint(2000, 1500), { m_monitor });
        const QRect placed(corner, m_slave);
        QVERIFY(!placed.intersects(m_monitor));
        const bool besideIt = corner.x() == 1920 && corner.y() <= 1080 - 200;
        const bool belowIt = corner.y() == 1080 && corner.x() <= 1920 - 200;
        QVERIFY(besideIt || belowIt);
    }

    void differentSizesLineUpAtTopOrBottom()
    {
        const QSize small(1280, 720);
        QCOMPARE(snapToEdge(small, QPoint(1950, 20), { m_monitor }), QPoint(1920, 0));
        QCOMPARE(snapToEdge(small, QPoint(1950, 340), { m_monitor }), QPoint(1920, 360)); // bottoms
        QCOMPARE(snapToEdge(small, QPoint(1950, 180), { m_monitor }), QPoint(1920, 180));
    }

    void neverOverlapsAnotherScreen()
    {
        const QRect second(1920, 0, 1920, 1080);
        const QList<QRect> others{ m_monitor, second };
        // Right of the first monitor is taken by the second one.
        const QPoint placed = snapToEdge(m_slave, QPoint(1800, 100), others);
        const QRect rect(placed, m_slave);
        QVERIFY(!rect.intersects(m_monitor));
        QVERIFY(!rect.intersects(second));

        // A second slave attaches to the first slave's free side.
        const QRect firstSlave(1920, 0, 1920, 1080);
        QCOMPARE(snapToEdge(m_slave, QPoint(3700, 10), { m_monitor, firstSlave }), QPoint(3840, 0));
    }

    void withNothingToSnapToThePositionIsKept()
    {
        QCOMPARE(snapToEdge(m_slave, QPoint(12, 34), {}), QPoint(12, 34));
    }
};

QTEST_APPLESS_MAIN(TestLayout)
#include "tst_layout.moc"
