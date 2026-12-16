/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/occ_handle.h"
#include "../base/quantity.h"
#include "../base/signal.h"
#include "gui_vkey_mouse.h"

#include <V3d_View.hxx>
#include <memory>

namespace Mayo {

// Normalized 6DoF input of a 3D mouse(eg 3Dconnexion SpaceMouse), each component is within [-1, 1]
// Axes follow the HID convention of 3Dconnexion devices:
//     translation: x -> right, y -> towards the user, z -> down
//     rotation: around these same axes(right-hand rule)
struct SpaceMouseMotion {
    double tx = 0.;
    double ty = 0.;
    double tz = 0.;
    double rx = 0.;
    double ry = 0.;
    double rz = 0.;

    bool isIdle() const {
        return tx == 0. && ty == 0. && tz == 0. && rx == 0. && ry == 0. && rz == 0.;
    }
};

// Options controlling how 3D mouse input is turned into camera motion
struct SpaceMouseOptions {
    // Multiplier applied to all navigation speeds
    double sensitivity = 1.;
    // Fraction of the axis range(within [0, 1[) ignored around the neutral position
    double deadZone = 0.;
    // Only the axis with the strongest input is taken into account
    bool dominantAxisOnly = false;
    // Reverse direction of pan/zoom and of rotation axes
    bool invertTranslation = false;
    bool invertRotation = false;
};

class V3dViewController {
public:
    enum class DynamicAction {
        None,
        Panning,
        Rotation,
        Zoom,
        WindowZoom,
        InstantZoom,
        SpaceMouse
    };

    struct IRubberBand {
        virtual ~IRubberBand() = default;
        virtual void updateGeometry(int x, int y, int width, int height) = 0;
        virtual void setVisible(bool on) = 0;
    };

    // TODO Pass GraphicsViewPtr so AIS_ViewController can use AIS context (see zoomAt())
    explicit V3dViewController(const OccHandle<V3d_View>& view);
    virtual ~V3dViewController();

    DynamicAction currentDynamicAction() const;
    bool hasCurrentDynamicAction() const;

    void zoomIn();
    void zoomOut();

    // Rotates the view point around an axis of frame of reference for which the origin is the
    // eye of the projection
    void turn(V3d_TypeOfAxe axis, QuantityAngle angle);

    double instantZoomFactor() const;
    void setInstantZoomFactor(double factor);

    // Moves the camera from 3D mouse input, in "object mode": the model follows the movements of
    // the device cap. Rotation is done around the gravity center of the visible objects
    // 'timeStep' is the time elapsed(in seconds) since previous call
    void spaceMouseMove(const SpaceMouseMotion& motion, double timeStep);
    void spaceMouseStop();

    const SpaceMouseOptions& spaceMouseOptions() const;
    void setSpaceMouseOptions(const SpaceMouseOptions& options);

    // Signals
    Signal<DynamicAction> signalDynamicActionStarted;
    Signal<DynamicAction> signalDynamicActionEnded;
    Signal<> signalViewScaled;
    Signal<int, int> signalMouseMoved; // x,y: mouse position in view
    Signal<Aspect_VKeyMouse> signalMouseButtonClicked;
    Signal<bool> signalMultiSelectionToggled;

protected:
    struct Position { int x; int y; };

    virtual void startDynamicAction(DynamicAction dynAction);
    virtual void stopDynamicAction();

    bool isRotationStarted() const;
    bool isPanningStarted() const;
    bool isZoomStarted() const;
    bool isWindowZoomingStarted() const;

    void rotation(const Position& currPos);
    void pan(const Position& prevPos, const Position& currPos);
    void zoom(const Position& prevPos, const Position& currPos);
    void zoomAt(const Position& currPos, double delta);

    void windowFitAll(const Position& posMin, const Position& posMax);

    void windowZoomRubberBand(const Position& currPos);
    void windowZoom(const Position& currPos);

    void startInstantZoom(const Position& currPos);
    void stopInstantZoom();

    virtual std::unique_ptr<IRubberBand> createRubberBand() = 0;
    void drawRubberBand(const Position& posMin, const Position& posMax);
    void hideRubberBand();

    void backupCamera();
    void restoreCamera();

    virtual void redrawView();

private:
    class Private;
    Private* const d = nullptr;
};

} // namespace Mayo
