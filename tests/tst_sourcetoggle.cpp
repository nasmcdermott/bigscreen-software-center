/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    M1.1: SourceModel enable/disable — the QML/model layer is tested with an
    injectable toggle backend (never touches real repositories or remotes;
    the real backends are thin libflatpak/DBus wrappers kept out of scope
    for unit tests).
*/

#include <QEventLoop>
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
    static QSignalSpy *finishedSpy(SourceModel *model)
    {
        auto *spy = new QSignalSpy(model, &SourceModel::sourceToggleFinished);
        return spy; // parent-less; test keeps ownership via QScopedPointer in cases
    }
};

void SourceToggleTest::toggleUpdatesRowAndEmitsFinished()
{
    SourceModel model;
    QVERIFY(model.rowCount() > 0);

    // inject a fake backend: always succeeds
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
    const QModelIndex idx = model.index(0);
    const QString id = idx.data(SourceModel::IdRole).toString();
    const bool wasEnabled = idx.data(SourceModel::EnabledRole).toBool();

    model.setSourceEnabled(id, !wasEnabled);
    QVERIFY(spy.wait(2000));

    QCOMPARE(calls, 1);
    QCOMPARE(calledId, id);
    QCOMPARE(calledEnabled, !wasEnabled);

    // row flipped in-place
    QCOMPARE(model.index(0).data(SourceModel::EnabledRole).toBool(), !wasEnabled);
    // exactly one finished signal: ok, empty error, id, requested state
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), true);
    QVERIFY(spy.at(0).at(1).toString().isEmpty());
    QCOMPARE(spy.at(0).at(2).toString(), id);
    QCOMPARE(spy.at(0).at(3).toBool(), !wasEnabled);
}

void SourceToggleTest::toggleFailureKeepsRowAndReportsError()
{
    SourceModel model;
    model.setToggleFunction([](const SourceModel::Row &, bool) {
        return SourceModel::ToggleResult{false, QStringLiteral("backend said no")};
    });

    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);
    const QModelIndex idx = model.index(0);
    const QString id = idx.data(SourceModel::IdRole).toString();
    const bool wasEnabled = idx.data(SourceModel::EnabledRole).toBool();

    model.setSourceEnabled(id, !wasEnabled);
    QVERIFY(spy.wait(2000));

    // row state unchanged on failure
    QCOMPARE(model.index(0).data(SourceModel::EnabledRole).toBool(), wasEnabled);
    QCOMPARE(spy.at(0).at(0).toBool(), false);
    QCOMPARE(spy.at(0).at(1).toString(), QStringLiteral("backend said no"));
}

void SourceToggleTest::unknownSourceReportsError()
{
    SourceModel model;
    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);

    model.setSourceEnabled(QStringLiteral("no.such.source"), false);
    // synchronous error path: no wait needed, but allow the loop to settle
    QVERIFY(spy.count() == 1 || spy.wait(2000));

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), false);
    QVERIFY(spy.at(0).at(1).toString().contains(QStringLiteral("no.such.source")));
}

void SourceToggleTest::noOpWhenStateAlreadyMatches()
{
    SourceModel model;
    int calls = 0;
    model.setToggleFunction([&](const SourceModel::Row &, bool) {
        ++calls;
        return SourceModel::ToggleResult{true, {}};
    });

    QSignalSpy spy(&model, &SourceModel::sourceToggleFinished);
    const bool enabled = model.index(0).data(SourceModel::EnabledRole).toBool();

    model.setSourceEnabled(model.index(0).data(SourceModel::IdRole).toString(), enabled);
    QVERIFY(spy.count() == 1 || spy.wait(2000));

    QCOMPARE(calls, 0); // backend never contacted
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), true);
}

QTEST_MAIN(SourceToggleTest)
#include "tst_sourcetoggle.moc"
