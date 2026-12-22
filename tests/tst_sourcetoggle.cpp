/*
    SPDX-License-Identifier: GPL-3.0-or-later

    SourceModel toggle tests use explicit fixture rows and an injected backend;
    no real repositories or remotes are touched.
*/

#include <QSignalSpy>
#include <QTest>

#include "sourcemodel.h"

class SourceToggleTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void toggleUpdatesRowAndEmitsFinished();
    void toggleFailureKeepsRowAndReportsError();
    void unknownSourceReportsError();
    void noOpWhenStateAlreadyMatches();

private:
    static void addSource(SourceModel &model)
    {
        SourceModel::Row row;
        row.id = QStringLiteral("packagekit:fixture");
        row.backendId = QStringLiteral("fixture");
        row.name = QStringLiteral("Fixture native source");
        row.kind = SourceModel::Kind::PackageKitRepo;
        row.enabled = true;
        model.setRowsForTesting({row});
    }
};

void SourceToggleTest::toggleUpdatesRowAndEmitsFinished()
{
    SourceModel model;
    addSource(model);

    int calls = 0;
    QString calledId;
    bool calledEnabled = true;
    model.setToggleFunction([&](const SourceModel::Row &row, bool enabled) {
        ++calls;
        calledId = row.id;
        calledEnabled = enabled;
        return SourceModel::ToggleResult{true, {}};
    });

    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);
    const QString id = model.index(0).data(SourceModel::IdRole).toString();
    model.setSourceEnabled(id, false);
    QVERIFY(spy.wait(2000));

    QCOMPARE(calls, 1);
    QCOMPARE(calledId, id);
    QCOMPARE(calledEnabled, false);
    QCOMPARE(model.index(0).data(SourceModel::EnabledRole).toBool(), false);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), true);
    QVERIFY(spy.at(0).at(1).toString().isEmpty());
    QCOMPARE(spy.at(0).at(2).toString(), id);
    QCOMPARE(spy.at(0).at(3).toBool(), false);
}

void SourceToggleTest::toggleFailureKeepsRowAndReportsError()
{
    SourceModel model;
    addSource(model);
    model.setToggleFunction([](const SourceModel::Row &, bool) {
        return SourceModel::ToggleResult{false, QStringLiteral("backend said no")};
    });

    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);
    const QString id = model.index(0).data(SourceModel::IdRole).toString();
    model.setSourceEnabled(id, false);
    QVERIFY(spy.wait(2000));

    QCOMPARE(model.index(0).data(SourceModel::EnabledRole).toBool(), true);
    QCOMPARE(spy.at(0).at(0).toBool(), false);
    QCOMPARE(spy.at(0).at(1).toString(), QStringLiteral("backend said no"));
}

void SourceToggleTest::unknownSourceReportsError()
{
    SourceModel model;
    addSource(model);
    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);

    model.setSourceEnabled(QStringLiteral("no.such.source"), false);

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), false);
    QVERIFY(spy.at(0).at(1).toString().contains(QStringLiteral("no.such.source")));
}

void SourceToggleTest::noOpWhenStateAlreadyMatches()
{
    SourceModel model;
    addSource(model);
    int calls = 0;
    model.setToggleFunction([&](const SourceModel::Row &, bool) {
        ++calls;
        return SourceModel::ToggleResult{true, {}};
    });

    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);
    model.setSourceEnabled(model.index(0).data(SourceModel::IdRole).toString(), true);

    QCOMPARE(calls, 0);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), true);
}

QTEST_MAIN(SourceToggleTest)
#include "tst_sourcetoggle.moc"
