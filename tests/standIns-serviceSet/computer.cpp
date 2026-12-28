// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// KWin mouse and touchpad, PowerDevil, UPower; the first two go on the session bus
#include "base.h"

using namespace Qt::StringLiterals;

static const QString Root = u"/org/kde/KWin/InputDevice"_s, Devices = u"org.kde.KWin.InputDevice"_s;

class FakeKwin : public Replacement
{
public:
    FakeKwin() : Replacement(u"org.kde.KWin"_s)
    {
        objects[Root][u"org.kde.KWin.InputDeviceManager"_s] = {{u"devicesSysNames"_s, QStringList{u"event1"_s, u"event2"_s, u"event3"_s}}};
        const QVariantMap sharedReason{{u"pointer"_s, true}, {u"touchpad"_s, false}, {u"alphaNumericKeyboard"_s, false}, {u"enabled"_s, true}, {u"pointerAcceleration"_s, 0.0},
            {u"pointerAccelerationProfileAdaptive"_s, true}, {u"pointerAccelerationProfileFlat"_s, false}, {u"leftHanded"_s, false}, {u"naturalScroll"_s, false},
            {u"scrollFactor"_s, 1.0}};
        auto keyboard = sharedReason, mouse = sharedReason, touch = sharedReason;
        keyboard.insert({{u"name"_s, u"Klávesnice s kolečkem"_s}, {u"alphaNumericKeyboard"_s, true}, {u"leftHanded"_s, true}});
        mouse.insert({{u"name"_s, u"Myš MX Master 3"_s}});
        touch.insert({{u"name"_s, u"Touchpad"_s}, {u"touchpad"_s, true}, {u"naturalScroll"_s, true}, {u"tapToClick"_s, true}, {u"disableWhileTyping"_s, true}, {u"disableEventsOnExternalMouse"_s, false}});
        for (const auto &j : {u"supportsMiddleEmulation"_s, u"supportsScrollOnButtonDown"_s}) mouse.insert(j, true);
        for (const auto &j : {u"middleEmulation"_s, u"middleEmulationEnabledByDefault"_s, u"scrollOnButtonDown"_s, u"scrollOnButtonDownEnabledByDefault"_s}) mouse.insert(j, false);
        for (const auto &j : {u"supportsClickMethodAreas"_s, u"supportsClickMethodClickfinger"_s, u"clickMethodClickfinger"_s, u"supportsLeftHanded"_s, u"supportsScrollEdge"_s, u"supportsScrollTwoFinger"_s, u"scrollTwoFinger"_s, u"tapAndDrag"_s, u"tapAndDragEnabledByDefault"_s}) touch.insert(j, true);
        for (const auto &j : {u"clickMethodAreas"_s, u"leftHandedEnabledByDefault"_s, u"scrollEdge"_s, u"scrollEdgeEnabledByDefault"_s, u"tapDragLock"_s, u"tapDragLockEnabledByDefault"_s}) touch.insert(j, false);
        touch.insert(u"tapFingerCount"_s, 3);
        objects[Root + u"/event1"_s][Devices] = keyboard;
        objects[Root + u"/event2"_s][Devices] = mouse;
        objects[Root + u"/event3"_s][Devices] = touch;
    }
protected:
    // KWin silently drops a wrong type, the test should catch it
    bool maySet(const QString &c, const QString &j, const QVariant &h) override { return objects[c][Devices][j].metaType() == h.metaType(); }
};

class FakePowerDevil : public Replacement
{
public:
    FakePowerDevil() : Replacement(u"org.kde.Solid.PowerManagement"_s) { method_name(u"org.kde.Solid.PowerManagement.refreshStatus"_s, {}, false, [this](const auto &m) { respond(m); }); }
};

class FakeUpower : public Replacement
{
public:
    FakeUpower() : Replacement(u"org.freedesktop.UPower"_s)
    {
        objects[u"/org/freedesktop/UPower"_s][u"org.freedesktop.UPower"_s] = {{u"LidIsPresent"_s, true}, {u"OnBattery"_s, true}};
        objects[u"/org/freedesktop/UPower/devices/DisplayDevice"_s][u"org.freedesktop.UPower.Device"_s] = {{u"IsPresent"_s, true}, {u"Type"_s, 2u}, {u"Percentage"_s, 64.0},
            {u"State"_s, 2u}, {u"TimeToEmpty"_s, qlonglong(9000)}, {u"TimeToFull"_s, qlonglong(0)}};
    }
};

class FakePerformance : public Replacement
{
public:
    FakePerformance() : Replacement(u"net.hadess.PowerProfiles"_s)
    {
        QList<QVariantMap> p;
        for (const auto &j : {u"power-saver"_s, u"balanced"_s, u"performance"_s})
            p << QVariantMap{{u"Profile"_s, j}};
        objects[u"/net/hadess/PowerProfiles"_s][name] = {{u"ActiveProfile"_s, u"balanced"_s}, {u"Profiles"_s, QVariant::fromValue(p)}};
    }
};

QList<Replacement *> computer() { return {new FakeKwin, new FakePowerDevil, new FakeUpower, new FakePerformance}; }
