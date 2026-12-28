#include <QtTest>

#include "core/ViewSize.h"

using namespace floofy;

class TestViewSize : public QObject
{
    Q_OBJECT

private slots:
    void theDesktopFillsThePage_data()
    {
        QTest::addColumn<QSize>("area");
        QTest::addColumn<double>("ratio");
        QTest::addColumn<QSize>("size");
        QTest::addColumn<int>("scale");

        QTest::newRow("even") << QSize(1320, 1062) << 1.0 << QSize(1320, 1062) << 100;
        QTest::newRow("odd") << QSize(1321, 1063) << 1.0 << QSize(1320, 1062) << 100;
        QTest::newRow("scaled master") << QSize(1980, 1594) << 1.5 << QSize(1980, 1594) << 150;
        QTest::newRow("odd scale") << QSize(1650, 1328) << 1.25 << QSize(1650, 1328) << 125;
        QTest::newRow("full screen in 4K") << QSize(3840, 2160) << 2.0 << QSize(3840, 2160) << 200;
        // The shape stays, so there are no bars.
        QTest::newRow("too small") << QSize(560, 640) << 1.0 << QSize(800, 914) << 100;
        QTest::newRow("too low") << QSize(1200, 300) << 1.0 << QSize(2400, 600) << 100;
        // Fewer pixels than the page has, so text must be smaller to look the same.
        QTest::newRow("5K") << QSize(5120, 2880) << 2.0 << QSize(4096, 2304) << 160;
        QTest::newRow("too wide") << QSize(5120, 1440) << 1.0 << QSize(4096, 1152) << 100;
        // No size with this shape would do.
        QTest::newRow("a strip") << QSize(200, 2000) << 1.0 << QSize(800, 2304) << 100;
    }
    void theDesktopFillsThePage()
    {
        QFETCH(QSize, area);
        QFETCH(double, ratio);
        for (const quint8 mode : { ViewMode::FitAlone, ViewMode::FitBeside }) {
            const ViewRequest request = viewRequestFor(mode, area, ratio, 59.94);
            QCOMPARE(request.mode, mode);
            QTEST(QSize(request.width, request.height), "size");
            QTEST(int(request.scale), "scale");
            QCOMPARE(request.refresh, quint16(60));
        }
    }

    void everySizeIsUsable()
    {
        for (int width = 1; width < 9000; width += 37) {
            for (int height = 1; height < 5000; height += 41) {
                const ViewRequest request = viewRequestFor(ViewMode::FitAlone, QSize(width, height), 1.0, 60);
                QVERIFY(request.width % 2 == 0 && request.height % 2 == 0);
                QVERIFY(request.width >= kSmallestDesktop.width() && request.width <= kLargestDesktop.width());
                QVERIFY(request.height >= kSmallestDesktop.height() && request.height <= kLargestDesktop.height());
            }
        }
    }

    void theOwnScreenNeedsNoSize()
    {
        const ViewRequest request = viewRequestFor(ViewMode::OwnScreen, QSize(1320, 1062), 1.5, 144);
        QCOMPARE(request.mode, quint8(ViewMode::OwnScreen));
        QCOMPARE(QSize(request.width, request.height), QSize(0, 0));
    }

    void thePictureIsOnlyScaledWhenItMustBe()
    {
        // What comes back for an odd page lacks a pixel; that is no reason to blur it.
        QCOMPARE(pictureSizeIn(QSize(1321, 1063), QSize(1320, 1062)), QSize(1320, 1062));
        QCOMPARE(pictureSizeIn(QSize(1320, 1062), QSize(1320, 1062)), QSize(1320, 1062));
        QCOMPARE(pictureSizeIn(QSize(1320, 1062), QSize(2560, 1440)), QSize(1320, 742));
        QCOMPARE(pictureSizeIn(QSize(2560, 1440), QSize(1280, 720)), QSize(2560, 1440));
        QCOMPARE(pictureSizeIn(QSize(1000, 1062), QSize(1002, 1062)).width(), 1000);
    }
};

QTEST_GUILESS_MAIN(TestViewSize)
#include "tst_viewsize.moc"
