#include "updatechecker.h"

#include <QtTest>

class TestUpdateChecker : public QObject
{
    Q_OBJECT

private slots:
    void newerVersion();
    void sameOrOlderVersion();
    void unparseableVersion();
};

void TestUpdateChecker::newerVersion()
{
    QVERIFY(UpdateChecker::isNewer(QStringLiteral("v0.1.4"), QStringLiteral("0.1.3")));
    QVERIFY(UpdateChecker::isNewer(QStringLiteral("0.2.0"), QStringLiteral("0.1.9")));
    QVERIFY(UpdateChecker::isNewer(QStringLiteral("v1.0.0"), QStringLiteral("0.9.9")));
}

void TestUpdateChecker::sameOrOlderVersion()
{
    QVERIFY(!UpdateChecker::isNewer(QStringLiteral("v0.1.3"), QStringLiteral("0.1.3")));
    QVERIFY(!UpdateChecker::isNewer(QStringLiteral("v0.1.2"), QStringLiteral("0.1.3")));
}

void TestUpdateChecker::unparseableVersion()
{
    QVERIFY(!UpdateChecker::isNewer(QStringLiteral("latest"), QStringLiteral("0.1.3")));
    QVERIFY(!UpdateChecker::isNewer(QString(), QStringLiteral("0.1.3")));
}

QTEST_GUILESS_MAIN(TestUpdateChecker)
#include "tst_updatechecker.moc"
