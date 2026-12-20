/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "measure_tool.h"
#include "../base/string_conv.h"
#include "../base/unit_system.h"
#include "../base/text_id.h"
#include "../graphics/graphics_object_ptr.h"

#include <AIS_Circle.hxx>
#include <AIS_Line.hxx>
#include <AIS_Point.hxx>
#include <AIS_TextLabel.hxx>
#include <Graphic3d_GraphicDriver.hxx>
#include <gp_Circ.hxx>
#include <Quantity_Color.hxx>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Mayo {

// Provides parameters to configure IMeasureDisplay objects
struct MeasureDisplayConfig {
    LengthUnit lengthUnit = LengthUnit::Millimeter;
    AngleUnit angleUnit = AngleUnit::Degree;
    AreaUnit areaUnit = AreaUnit::SquareMillimeter;
    VolumeUnit volumeUnit = VolumeUnit::CubicMillimeter;
    DoubleToStringOptions doubleToStringOptions;
    double devicePixelRatio = 1.;
};

// Provides an interface to textual/graphics representation of a measure
class IMeasureDisplay {
public:
    virtual ~IMeasureDisplay() = default;

    // Update the textual and graphical representations regarding some display configuration
    virtual void update(const MeasureDisplayConfig& config) = 0;

    // Textual representation of the measure
    virtual std::string text() const = 0;

    // Count of objects for the 3D graphics representation of the measure
    virtual int graphicsObjectsCount() const = 0;

    // 3D graphics object at index 'i'
    // Valid index is within [0 .. graphicsObjectsCount[
    virtual GraphicsObjectPtr graphicsObjectAt(int i) const = 0;

    // Adapt 3D graphics objects to what is supported by 'driver'
    // This function must be called before adding the graphical objects to the 3D scene(Mayo::GraphicsScene
    // or AIS_InteractiveContext)
    virtual void adaptGraphics(const OccHandle<Graphic3d_GraphicDriver>& driver) = 0;

    // Whether "sum" mode is supported by the measure display
    // This is relevant when multiple measureable 3D objects are selected. The cumulative sum of
    // each measure is computed and made available in the textual and/or graphics representations
    virtual bool isSumSupported() const = 0;

    // Add 'other' to this measure display(see isSumSupported())
    // 'other' should be of the same base type as this IMeasureDisplay object
    virtual void sumAdd(const IMeasureDisplay& other) = 0;
};

// Base class for IMeasureDisplay implementations
class BaseMeasureDisplay : public IMeasureDisplay {
    MAYO_DECLARE_TEXT_ID_FUNCTIONS(Mayo::BaseMeasureDisplay)
public:
    std::string text() const override { return m_text; }

    // Factory method to create an IMeasureDisplay object suited to input measure value
    static std::unique_ptr<IMeasureDisplay> createFrom(MeasureType type, const MeasureValue& value);
    static std::unique_ptr<IMeasureDisplay> createEmptySum(MeasureType type);

    void adaptGraphics(const OccHandle<Graphic3d_GraphicDriver>& driver) override;

    bool isSumSupported() const override { return false; }
    void sumAdd(const IMeasureDisplay& other) override;

protected:
    void setText(std::string_view str) { m_text = str; }

    int sumCount() const { return m_sumCount; }
    std::string_view sumTextOr(std::string_view singleItemText) const;

    // Create formatted text for labelled quantity
    //   `strLabel`: short descriptive name of the quantity
    //   `trQty`: quantity value + unit name
    //   `config`: text options to be considered
    static std::string text(
        std::string_view strLabel,
        const UnitSystem::TranslateResult& trQty,
        const MeasureDisplayConfig& config
    );
    static std::string text(const gp_Pnt& pnt, const MeasureDisplayConfig& config);
    static std::string text(double value, const MeasureDisplayConfig& config);
    static std::string graphicsText(const gp_Pnt& pnt, const MeasureDisplayConfig& config);
    static void adaptScale(const OccHandle<AIS_TextLabel>& gfxText, const MeasureDisplayConfig& config);

    // Converts the UTF8 string to a TCollection_ExtendedString suitable for AIS_TextLabel display
    // Normalizes Unicode space variants (U+00A0, U+202F, U+2009, ...) to regular space (U+0020)
    // to work around a Font_TextFormatter limitation on Windows (still there on v7.9.x)
    static void setTextLabel(OccHandle<AIS_TextLabel> textLabel, const std::string& str);

    static void applyGraphicsDefaults(IMeasureDisplay* measureDisplay);

private:
    std::string m_text;
    int m_sumCount = 0;
};

// --
// -- Vertex
// --

class MeasureDisplayVertex : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayVertex(const gp_Pnt& pnt);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override { return 1; }
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

private:
    gp_Pnt m_pnt;
    OccHandle<AIS_TextLabel> m_gfxText{new AIS_TextLabel};
};

// --
// -- CircleCenter
// --

class MeasureDisplayCircleCenter : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayCircleCenter(const MeasureCircle& circle);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override;
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

private:
    gp_Circ m_circle;
    OccHandle<AIS_Point> m_gfxPoint;
    OccHandle<AIS_TextLabel> m_gfxText{new AIS_TextLabel};
    OccHandle<AIS_Circle> m_gfxCircle;
};

// --
// -- CircleDiameter
// --

class MeasureDisplayCircleDiameter : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayCircleDiameter(const MeasureCircle& circle);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override { return 3; }
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

private:
    static gp_Pnt diameterOpposedPnt(const gp_Pnt& pntOnCircle, const gp_Circ& circ);

    gp_Circ m_circle;
    OccHandle<AIS_Circle> m_gfxCircle;
    OccHandle<AIS_Line> m_gfxDiameter;
    OccHandle<AIS_TextLabel> m_gfxDiameterText{new AIS_TextLabel};
};

// --
// -- Distance
// --

class MeasureDisplayDistance : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayDistance(const MeasureDistance& dist);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override;
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

    bool isSumSupported() const override { return true; }
    void sumAdd(const IMeasureDisplay& other) override;

private:
    MeasureDistance m_dist;
    std::vector<OccHandle<AIS_Line>> m_gfxDistLines;
    OccHandle<AIS_TextLabel> m_gfxDistText{new AIS_TextLabel};
    OccHandle<AIS_Point> m_gfxPnt1;
    OccHandle<AIS_Point> m_gfxPnt2;
};

// --
// -- Path
// --

// Multi-step path. Each segment is drawn like a distance. The text lists the latest
// segment, then the running path from the first point. From-start total is the sum of
// the segment lengths, not the straight line from the first point to the current one.
class MeasureDisplayPath : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayPath(const MeasurePath& path);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override;
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

private:
    MeasurePath m_path;
    std::vector<GraphicsObjectPtr> m_gfxObjects;
    OccHandle<AIS_TextLabel> m_gfxSegmentText{new AIS_TextLabel};
    OccHandle<AIS_TextLabel> m_gfxPathText;
    OccHandle<AIS_Line> m_gfxSegmentX;
    OccHandle<AIS_Line> m_gfxSegmentY;
    OccHandle<AIS_Line> m_gfxSegmentZ;
    OccHandle<AIS_TextLabel> m_gfxSegmentXText;
    OccHandle<AIS_TextLabel> m_gfxSegmentYText;
    OccHandle<AIS_TextLabel> m_gfxSegmentZText;
    OccHandle<AIS_Line> m_gfxFromStartX;
    OccHandle<AIS_Line> m_gfxFromStartY;
    OccHandle<AIS_Line> m_gfxFromStartZ;
    OccHandle<AIS_TextLabel> m_gfxFromStartXText;
    OccHandle<AIS_TextLabel> m_gfxFromStartYText;
    OccHandle<AIS_TextLabel> m_gfxFromStartZText;
};

// --
// -- Angle
// --

class MeasureDisplayAngle : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayAngle(MeasureAngle angle);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override;
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

    bool isSumSupported() const override { return true; }
    void sumAdd(const IMeasureDisplay& other) override;

private:
    MeasureAngle m_angle;
    OccHandle<AIS_Line> m_gfxEntity1;
    OccHandle<AIS_Line> m_gfxEntity2;
    OccHandle<AIS_Circle> m_gfxAngle;
    OccHandle<AIS_TextLabel> m_gfxAngleText{new AIS_TextLabel};
};

// --
// -- Length
// --

class MeasureDisplayLength : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayLength(const MeasureLength& length);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override { return 1; }
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

    bool isSumSupported() const override { return true; }
    void sumAdd(const IMeasureDisplay& other) override;

private:
    MeasureLength m_length;
    OccHandle<AIS_TextLabel> m_gfxLenText{new AIS_TextLabel};
};

// --
// -- Area
// --

class MeasureDisplayArea : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayArea(const MeasureArea& area);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override { return 1; }
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

    bool isSumSupported() const override { return true; }
    void sumAdd(const IMeasureDisplay& other) override;

private:
    MeasureArea m_area;
    OccHandle<AIS_TextLabel> m_gfxAreaText{new AIS_TextLabel};
};

// --
// -- Bounding Box
// --

class MeasureDisplayBoundingBox : public BaseMeasureDisplay {
public:
    explicit MeasureDisplayBoundingBox(const MeasureBoundingBox& bnd);

    void update(const MeasureDisplayConfig& config) override;
    int graphicsObjectsCount() const override { return 6; }
    GraphicsObjectPtr graphicsObjectAt(int i) const override;

private:
    MeasureBoundingBox m_bnd;
    OccHandle<AIS_Point> m_gfxMinPoint;
    OccHandle<AIS_Point> m_gfxMaxPoint;
    OccHandle<AIS_InteractiveObject> m_gfxBox;
    OccHandle<AIS_TextLabel> m_gfxXLengthText{new AIS_TextLabel};
    OccHandle<AIS_TextLabel> m_gfxYLengthText{new AIS_TextLabel};
    OccHandle<AIS_TextLabel> m_gfxZLengthText{new AIS_TextLabel};
};

} // namespace Mayo
