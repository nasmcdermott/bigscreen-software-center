// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>

class UiSettings : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double scale READ scale WRITE setScale NOTIFY scaleChanged)

public:
    explicit UiSettings(QObject *parent = nullptr);

    double scale() const;
    void setScale(double scale);

    Q_INVOKABLE void reset();

Q_SIGNALS:
    void scaleChanged();

private:
    double m_scale = 1.0;
};
