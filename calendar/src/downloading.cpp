// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "downloading.h"
#include <QFile>
#include <QNetworkReply>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace Calendar {
Downloading::Downloading(const QString &folder, QObject *parent) : QObject(parent), m_folder(folder) { m_network.setTransferTimeout(30'000); }

void Downloading::add(const QUrl &address, const QString &tint, const Done &done)
{
    LinkItem o;
    o.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    o.address = address.toString(QUrl::FullyEncoded);
    o.tint = tint;
    download(o, true, done);
}
void Downloading::restore(const LinkItem &o, const Done &done) { download(o, false, done); }

void Downloading::download(const LinkItem &o, bool fresh, const Done &done)
{
    QNetworkRequest r{QUrl(o.address, QUrl::StrictMode)};
    // Redirect only to an equally safe address
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    r.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    if (!fresh && QFile::exists(linkFolder(m_folder) + u'/' + o.id + u".ics"_s)) {
        if (!o.etag.isEmpty())
            r.setRawHeader("If-None-Match", o.etag);
        if (!o.changed.isEmpty())
            r.setRawHeader("If-Modified-Since", o.changed);
    }
    ++m_isRunning;
    auto *answer = m_network.get(r);
    connect(answer, &QNetworkReply::downloadProgress, answer, [answer](qint64 installed, qint64 total) {
        if (qMax(installed, total) > MaxCalendar) {
            answer->setProperty("big", true);
            answer->abort();
        }
    });
    connect(answer, &QNetworkReply::finished, this, [=, this] {
        answer->deleteLater();
        --m_isRunning;
        const int code = answer->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = answer->error() == QNetworkReply::NoError ? answer->readAll() : QByteArray();
        const bool without = code == 304;
        QString error;
        if (answer->property("big").toBool())
            error = u"big"_s;
        else if (code == 401 || code == 403 || code == 404 || code == 410)
            error = u"invalid"_s;
        else if (!without && (answer->error() != QNetworkReply::NoError || code != 200))
            error = u"connection"_s;
        else if (!without && !isCalendar(data))
            error = u"notCalendar"_s;

        const auto ted = QDateTime::currentDateTimeUtc();
        LinkItem v = o;
        const auto modify = [&](LinkItem &x) {
            x.attempted = ted;
            x.error = error;
            if (error.isEmpty())
                x.downloaded = ted;
            if (error.isEmpty() && !without) {
                x.etag = answer->rawHeader("ETag");
                x.changed = answer->rawHeader("Last-Modified");
            }
            v = x;
        };
        if (fresh && error.isEmpty()) {
            v.label = calendarTitle(data);
            if (v.label.isEmpty())
                v.label = QUrl(o.address).host();
            if (!saveLink(m_folder, v) || !editLink(m_folder, o.id, modify, data)) {
                eraseLink(m_folder, o.id);
                error = u"spot"_s;
            }
        } else if (!fresh && !editLink(m_folder, o.id, modify, data) && error.isEmpty()) {
            error = u"spot"_s;
        }
        done(error, v);
    });
}
}
