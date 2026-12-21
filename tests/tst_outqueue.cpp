#include <QtTest>

#include "core/OutQueue.h"

using namespace floofy;

class TestOutQueue : public QObject
{
    Q_OBJECT

private:
    static OutEvent move(int target, int x)
    {
        OutEvent event;
        event.type = OutEvent::Move;
        event.target = target;
        event.x = x;
        return event;
    }

    static OutEvent click(int target)
    {
        OutEvent event;
        event.type = OutEvent::Button;
        event.target = target;
        return event;
    }

private slots:
    void consecutiveMovesMergeIntoTheNewest()
    {
        OutQueue queue;
        QVERIFY(queue.push(move(1, 10)));  // was empty: wake the consumer
        QVERIFY(!queue.push(move(1, 20)));
        QVERIFY(!queue.push(move(1, 30)));

        const std::vector<OutEvent> events = queue.drain();
        QCOMPARE(events.size(), std::size_t(1));
        QCOMPARE(events[0].x, 30);
        QVERIFY(queue.drain().empty());
        QVERIFY(queue.push(move(1, 40))); // empty again
    }

    void movesDoNotMergeAcrossOtherEventsOrSlaves()
    {
        OutQueue queue;
        queue.push(move(1, 10));
        queue.push(click(1));
        queue.push(move(1, 20));
        queue.push(move(2, 30));
        queue.push(move(2, 40));

        const std::vector<OutEvent> events = queue.drain();
        QCOMPARE(events.size(), std::size_t(4));
        QCOMPARE(events[0].x, 10);
        QCOMPARE(events[1].type, OutEvent::Button);
        QCOMPARE(events[2].x, 20);
        QCOMPARE(events[3].target, 2);
        QCOMPARE(events[3].x, 40);
    }
};

QTEST_APPLESS_MAIN(TestOutQueue)
#include "tst_outqueue.moc"
