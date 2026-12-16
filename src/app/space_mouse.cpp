/****************************************************************************
** Copyright (c) 2026, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

// windows.h must be included prior to any OpenCascade header, otherwise OpenCascade disables
// parts of it(eg raw input API), see Standard_Macro.hxx
#ifdef _WIN32
#  include <windows.h>
#endif

#include "space_mouse.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimerEvent>
#include <QtGui/QGuiApplication>
#include <Standard_Version.hxx>

#include <algorithm>
#include <cstdint>

#if defined(Q_OS_WIN) && OCC_VERSION_HEX >= 0x070500
#  define MAYO_SPACEMOUSE_WIN_RAWINPUT
#endif

#ifdef MAYO_SPACEMOUSE_WIN_RAWINPUT
#  include <QtCore/QAbstractNativeEventFilter>
#  include <WNT_HIDSpaceMouse.hxx>
#  include <cstdint>
#  include <vector>
#endif

namespace Mayo {

namespace {

// Sampling interval of the device state while the cap is moved
constexpr int SpaceMouse_SampleIntervalMs = 15;

// Upper bound of time step, avoids big jumps when event loop was busy(eg during model loading)
constexpr double SpaceMouse_MaxTimeStep = 0.1;

double clampAxis(double value)
{
    return std::clamp(value, -1., 1.);
}

// Raw axis values of HID reports are signed 16-bit little-endian integers, nominal range is
// [-350, 350] but values can go beyond at full deflection(they're clamped later on)
[[maybe_unused]] double hidAxisValue(const uint8_t* data)
{
    const auto raw = static_cast<int16_t>(uint16_t(data[0]) | (uint16_t(data[1]) << 8));
    return raw / 350.;
}

#ifdef MAYO_SPACEMOUSE_WIN_RAWINPUT

#  if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
using NativeEventResult = qintptr;
#  else
using NativeEventResult = long;
#  endif

// Reads WM_INPUT messages of HID multi-axis controllers and forwards them to SpaceMouse object
class SpaceMouseWinRawInput : public QAbstractNativeEventFilter {
public:
    explicit SpaceMouseWinRawInput(SpaceMouse* spaceMouse)
        : m_spaceMouse(spaceMouse)
    {
    }

    static bool registerDevices()
    {
        // HID usage page "Generic Desktop", usage "Multi-axis Controller"
        // Null target window: input follows the keyboard focus, so only the active application
        // receives the events
        RAWINPUTDEVICE device = {};
        device.usUsagePage = 0x01;
        device.usUsage = 0x08;
        device.dwFlags = 0;
        device.hwndTarget = nullptr;
        return ::RegisterRawInputDevices(&device, 1, sizeof(device)) != FALSE;
    }

    bool nativeEventFilter(const QByteArray& eventType, void* message, NativeEventResult*) override
    {
        if (eventType != "windows_generic_MSG")
            return false;

        auto msg = static_cast<const MSG*>(message);
        if (msg->message == WM_INPUT)
            this->processRawInput(reinterpret_cast<HRAWINPUT>(msg->lParam));

        return false; // Default processing(DefWindowProc) is still required for WM_INPUT
    }

private:
    void processRawInput(HRAWINPUT hRawInput)
    {
        UINT dataSize = 0;
        ::GetRawInputData(hRawInput, RID_INPUT, nullptr, &dataSize, sizeof(RAWINPUTHEADER));
        if (dataSize == 0)
            return;

        m_buffer.resize(dataSize);
        const UINT readSize = ::GetRawInputData(
            hRawInput, RID_INPUT, m_buffer.data(), &dataSize, sizeof(RAWINPUTHEADER)
        );
        if (readSize != dataSize)
            return;

        auto rawInput = reinterpret_cast<const RAWINPUT*>(m_buffer.data());
        if (rawInput->header.dwType != RIM_TYPEHID)
            return;

        RID_DEVICE_INFO devInfo = {};
        devInfo.cbSize = sizeof(RID_DEVICE_INFO);
        UINT devInfoSize = sizeof(RID_DEVICE_INFO);
        const UINT devInfoRes = ::GetRawInputDeviceInfoW(
            rawInput->header.hDevice, RIDI_DEVICEINFO, &devInfo, &devInfoSize
        );
        if (devInfoRes != sizeof(RID_DEVICE_INFO))
            return;

        if (devInfo.hid.dwVendorId != WNT_HIDSpaceMouse::VENDOR_ID_LOGITECH
            && devInfo.hid.dwVendorId != WNT_HIDSpaceMouse::VENDOR_ID_3DCONNEXION)
        {
            return;
        }

        // A WM_INPUT message may carry several HID reports
        const DWORD reportSize = rawInput->data.hid.dwSizeHid;
        const BYTE* reportData = rawInput->data.hid.bRawData;
        for (DWORD i = 0; i < rawInput->data.hid.dwCount; ++i, reportData += reportSize)
            this->processReport(devInfo.hid.dwProductId, reportData, reportSize);
    }

    void processReport(DWORD productId, const BYTE* data, DWORD size)
    {
        if (size == 0)
            return;

        // Note: axis values are not decoded with WNT_HIDSpaceMouse::Translation()/Rotation(), as
        //       these functions switch to range [-32767, 32767] as soon as a raw value exceeds 350,
        //       which makes navigation stall at full deflection
        const WNT_HIDSpaceMouse report(productId, data, size);
        if (report.IsTranslation()) {
            const uint8_t* vec = data + 1; // Skip report ID
            m_spaceMouse->setTranslation(hidAxisValue(vec), hidAxisValue(vec + 2), hidAxisValue(vec + 4));
            // Some devices send translation and rotation in a single report
            if (report.IsRotation()) {
                vec += 6;
                m_spaceMouse->setRotation(hidAxisValue(vec), hidAxisValue(vec + 2), hidAxisValue(vec + 4));
            }
        }
        else if (report.IsRotation()) {
            const uint8_t* vec = data + 1; // Skip report ID
            m_spaceMouse->setRotation(hidAxisValue(vec), hidAxisValue(vec + 2), hidAxisValue(vec + 4));
        }

        if (report.IsKeyState()) {
            const uint32_t keyState = report.KeyState();
            for (unsigned short bit = 0; bit < 32; ++bit) {
                const uint32_t mask = uint32_t(1) << bit;
                const bool isPressed = (keyState & mask) != 0;
                const bool wasPressed = (m_keyState & mask) != 0;
                if (isPressed && !wasPressed) {
                    const Aspect_VKey key = report.HidToSpaceKey(bit);
                    if (key != Aspect_VKey_UNKNOWN)
                        m_spaceMouse->pressButton(key);
                }
            }

            m_keyState = keyState;
        }
    }

    SpaceMouse* m_spaceMouse = nullptr;
    std::vector<BYTE> m_buffer;
    uint32_t m_keyState = 0;
};

#endif // MAYO_SPACEMOUSE_WIN_RAWINPUT

} // namespace

SpaceMouse* SpaceMouse::instance()
{
#ifdef MAYO_SPACEMOUSE_WIN_RAWINPUT
    static SpaceMouse* spaceMouse = nullptr;
    static bool isInitialized = false;
    if (!isInitialized) {
        isInitialized = true;
        auto app = QCoreApplication::instance();
        if (app && SpaceMouseWinRawInput::registerDevices()) {
            spaceMouse = new SpaceMouse(app);
            // Note: filter object is intentionally never deleted, it must outlive the application
            app->installNativeEventFilter(new SpaceMouseWinRawInput(spaceMouse));
        }
    }

    return spaceMouse;
#else
    return nullptr;
#endif
}

SpaceMouse::SpaceMouse(QObject* parent)
    : QObject(parent)
{
    // Raw input is no longer received once the application is deactivated, so the last device
    // state can't be trusted anymore
    auto guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (guiApp) {
        QObject::connect(guiApp, &QGuiApplication::applicationStateChanged, this, [=](Qt::ApplicationState state) {
            if (state != Qt::ApplicationActive)
                this->reset();
        });
    }
}

void SpaceMouse::setTranslation(double x, double y, double z)
{
    m_motion.tx = clampAxis(x);
    m_motion.ty = clampAxis(y);
    m_motion.tz = clampAxis(z);
    this->updateTimer();
}

void SpaceMouse::setRotation(double x, double y, double z)
{
    m_motion.rx = clampAxis(x);
    m_motion.ry = clampAxis(y);
    m_motion.rz = clampAxis(z);
    this->updateTimer();
}

void SpaceMouse::pressButton(Aspect_VKey key)
{
    this->signalButtonPressed.send(key);
}

void SpaceMouse::reset()
{
    m_motion = {};
    this->updateTimer();
}

void SpaceMouse::timerEvent(QTimerEvent* event)
{
    if (event->timerId() != m_timerId)
        return QObject::timerEvent(event);

    const double timeStep = std::clamp(m_sampleTimer.restart() / 1000., 0., SpaceMouse_MaxTimeStep);
    this->signalMotion.send(m_motion, timeStep);
}

void SpaceMouse::updateTimer()
{
    const bool isMoving = !m_motion.isIdle();
    if (isMoving && m_timerId == 0) {
        m_sampleTimer.start();
        m_timerId = this->startTimer(SpaceMouse_SampleIntervalMs, Qt::PreciseTimer);
    }
    else if (!isMoving && m_timerId != 0) {
        this->killTimer(m_timerId);
        m_timerId = 0;
        this->signalMotionStopped.send();
    }
}

} // namespace Mayo
