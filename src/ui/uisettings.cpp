// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "uisettings.h"

#include <QSettings>
#include <QtGlobal>

namespace
{
constexpr double defaultScale = 1.0;
}

UiSettings::UiSettings(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    m_scale = qBound(0.8, settings.value(QStringLiteral("Ui/Scale"), defaultScale).toDouble(), 1.5);
}

double UiSettings::scale() const
{
    return m_scale;
}

void UiSettings::setScale(double scale)
{
    scale = qBound(0.8, scale, 1.5);
    if (qFuzzyCompare(m_scale, scale)) {
        return;
    }
    m_scale = scale;
    QSettings().setValue(QStringLiteral("Ui/Scale"), m_scale);
    emit scaleChanged();
}

void UiSettings::reset()
{
    setScale(defaultScale);
}
