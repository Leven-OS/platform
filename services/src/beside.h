// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QMetaObject>
#include <QPointer>
#include <QThreadPool>
#include <QCoreApplication>

// Runs slow work in the background and passes back the result, dropped if the receiver is gone
template<typename Work, typename Done>
void beside(QObject *who, Work work, Done done)
{
    QThreadPool::globalInstance()->start([who = QPointer<QObject>(who), work, done]() mutable {
        auto result = work();
        // Via the app: the pointer may only be read on the main thread
        QMetaObject::invokeMethod(qApp, [who, done, result = std::move(result)]() mutable { if (who) done(std::move(result)); }, Qt::QueuedConnection);
    });
}
