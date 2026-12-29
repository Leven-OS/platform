// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sharing.h"
#include "bus.h"
#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>

using namespace Qt::StringLiterals;

static const Bus::Goal Service{QStringLiteral(PROJECT_ID ".Devices"), u"/Devices"_s, QStringLiteral(PROJECT_ID ".Devices")};

static QVariantMap map(const QString &json) { return QJsonDocument::fromJson(json.toUtf8()).object().toVariantMap(); }

// The service sends only codes; no reply means it cannot start
static QString errorCode(const QDBusMessage &o)
{
    return o.errorName().endsWith(".Devices.Failure"_L1) ? o.errorMessage() : u"service"_s;
}

Sharing::Sharing(QObject *parent) : QObject(parent)
{
    auto s = QDBusConnection::sessionBus();
    s.connect(Service.service, Service.path, Service.iface, u"changed"_s, this, SLOT(refreshLater()));
    s.connect(Service.service, Service.path, Service.iface, u"is_attached"_s, this, SLOT(onAttach(QString)));
    s.connect(Service.service, Service.path, Service.iface, u"arrived"_s, this, SLOT(onArrival(QString)));
    s.connect(Service.service, Service.path, Service.iface, u"sending"_s, this, SLOT(onSending(QString)));
}

bool Sharing::paired()
{
    return QFile::exists(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/" PROJECT_ID "/devices/paired"_s);
}

bool Sharing::needed()
{
    return paired() || QFile::exists(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u"/" PROJECT_ID ".everyone"_s);
}

void Sharing::wake()
{
    if (needed())
        restore();
}

void Sharing::refreshLater()
{
    if (m_waiting)
        return;
    m_waiting = true;
    QTimer::singleShot(100, this, [this] { m_waiting = false; restore(); });
}

void Sharing::restore()
{
    Bus::call(this, Service, u"status"_s, {}, [this](const QDBusMessage &o) {
        m_loaded = true;
        if (Bus::failed(o)) {
            m_problem = errorCode(o);
        } else {
            m_status = map(o.arguments().value(0).toString());
            m_problem = m_status.value(u"problem"_s).toString();
        }
        Q_EMIT changed();
    }, QDBusConnection::sessionBus());
}

void Sharing::proved(const QString &method_name, const QVariantList &values)
{
    Bus::call(this, Service, method_name, values, [this](const QDBusMessage &o) {
        if (!Bus::failed(o))
            return;
        m_problem = errorCode(o);
        Q_EMIT changed();
    }, QDBusConnection::sessionBus());
}

void Sharing::turn_on(bool yes) { proved(u"turn_on"_s, {yes}); }
void Sharing::answer(const QString &id, bool yes) { proved(u"answer"_s, {id, yes}); }
void Sharing::setMode(const QString &mode)
{
    if (mode == "everyone"_L1) {
        proved(u"everyone"_s, {true});
    } else if (mode == "off"_L1) {
        turn_on(false);
    } else {
        proved(u"everyone"_s, {false});
        turn_on(true);
    }
}
void Sharing::copyCode() const { QGuiApplication::clipboard()->setText(m_code.value(u"text"_s).toString()); }
void Sharing::remove(const QString &id) { proved(u"remove"_s, {id}); }
void Sharing::leave_now() { proved(u"leave_now"_s, {}); }
void Sharing::attachCode(const QString &code)
{
    Bus::call(this, Service, u"attachCode"_s, {code}, [this](const QDBusMessage &o) {
        if (Bus::failed(o))
            Q_EMIT codeRejected(errorCode(o));
        else
            Q_EMIT codeAccepted(o.arguments().value(0).toString());
    }, QDBusConnection::sessionBus());
}
void Sharing::is_handled(qulonglong id) { proved(u"is_handled"_s, {id}); }

void Sharing::enqueue(const QString &method_name, const QVariantList &values)
{
    Bus::call(this, Service, method_name, values, [this](const QDBusMessage &o) {
        if (!Bus::failed(o))
            return;
        const QString proc = errorCode(o) == "disappeared"_L1 ? tr("The file isn't there any more.") : tr("Sharing isn't working. Look into Settings, Devices, Phone.");
        Bus::call(this, {u"org.freedesktop.Notifications"_s, u"/org/freedesktop/Notifications"_s, u"org.freedesktop.Notifications"_s}, u"Notify"_s,
                          {tr("Phone"), 0u, u"dialog-warning"_s, tr("It couldn't be sent"), proc, QStringList{}, QVariantMap{}, -1}, {}, QDBusConnection::sessionBus());
    }, QDBusConnection::sessionBus());
}
void Sharing::send(const QString &id, const QList<QUrl> &co)
{
    QStringList paths;
    for (const auto &u : co)
        if (u.isLocalFile())
            paths << u.toLocalFile();
    if (!paths.isEmpty())
        enqueue(u"send"_s, {id, paths});
}
void Sharing::sendText(const QString &id, const QString &text)
{
    if (!text.trimmed().isEmpty())
        enqueue(u"sendText"_s, {id, text});
}

void Sharing::requestCode()
{
    m_code.clear();
    Q_EMIT codeEdited();
    Bus::call(this, Service, u"code"_s, {}, [this](const QDBusMessage &o) {
        if (Bus::failed(o)) {
            m_problem = errorCode(o);
            Q_EMIT changed();
            return;
        }
        m_code = map(o.arguments().value(0).toString());
        Q_EMIT codeEdited();
    }, QDBusConnection::sessionBus());
}

void Sharing::onAttach(const QString &json) { Q_EMIT is_attached(map(json).value(u"name"_s).toString()); }
void Sharing::onArrival(const QString &json) { Q_EMIT arrived(map(json)); }
void Sharing::onSending(const QString &json) { Q_EMIT sending(map(json)); }
