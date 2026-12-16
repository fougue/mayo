/****************************************************************************
** Copyright (c) 2026, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/signal.h"
#include "../gui/v3d_view_controller.h"

#include <Aspect_VKey.hxx>
#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>

namespace Mayo {

// Provides input from 3D mice(eg 3Dconnexion SpaceMouse) at application level
//
// Device events are read directly from the HID layer(currently Windows raw input only, decoded with
// OpenCascade WNT_HIDSpaceMouse), so no vendor driver/SDK is needed
// Device state is sampled at a fixed rate while the cap is moved, and signalMotion is emitted with
// the time step elapsed since previous sample. This keeps navigation speed independent of the HID
// report rate of the device
class SpaceMouse : public QObject {
    Q_OBJECT
public:
    // Returns the application-wide SpaceMouse object, or nullptr if 3D mice are not supported on
    // the current platform. QCoreApplication must have been created before calling this function
    static SpaceMouse* instance();

    // Signals
    Signal<const SpaceMouseMotion&, double> signalMotion; // motion, time step(seconds)
    Signal<> signalMotionStopped;
    Signal<Aspect_VKey> signalButtonPressed;

    // Implementation API: called by the platform-specific input layer
    void setTranslation(double x, double y, double z);
    void setRotation(double x, double y, double z);
    void pressButton(Aspect_VKey key);
    void reset();

private:
    explicit SpaceMouse(QObject* parent);
    void timerEvent(QTimerEvent* event) override;
    void updateTimer();

    SpaceMouseMotion m_motion;
    int m_timerId = 0;
    QElapsedTimer m_sampleTimer;
};

} // namespace Mayo
