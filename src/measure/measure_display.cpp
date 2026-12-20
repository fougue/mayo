/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "measure_display.h"

#include "../base/geom_utils.h"
#include "../base/occ_handle.h"
#include "../base/text_id.h"
#include "../base/unit_system.h"
#include "measure_tool.h"

#include <AIS_DisplayMode.hxx>
#include <AIS_Shape.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <ElCLib.hxx>
#include <Geom_CartesianPoint.hxx>
#include <Geom_Circle.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <OpenGl_Context.hxx>
#include <Precision.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_TextAspect.hxx>
#include <Quantity_Color.hxx>

#include <fmt/format.h>
#include <cmath>
#include <utility>

namespace Mayo {

namespace {
struct MeasureDisplayI18N { MAYO_DECLARE_TEXT_ID_FUNCTIONS(Mayo::MeasureDisplayI18N) };

// Model units are millimeters. A smaller component is not part of the distance the user can see.
constexpr double axisComponentTolerance = 1e-4;

const char* axisLabelX = "<font color=\"#FF5500\">X</font>";
const char* axisLabelY = "<font color=\"#55FF00\">Y</font>";
const char* axisLabelZ = "<font color=\"#0077FF\">Z</font>";

Quantity_Color axisColorX()
{
    return Quantity_Color(1., 85. / 255., 0., Quantity_TOC_RGB); // #FF5500
}

Quantity_Color axisColorY()
{
    return Quantity_Color(85. / 255., 1., 0., Quantity_TOC_RGB); // #55FF00
}

Quantity_Color axisColorZ()
{
    return Quantity_Color(0., 119. / 255., 1., Quantity_TOC_RGB); // #0077FF
}

} // namespace

std::unique_ptr<IMeasureDisplay> BaseMeasureDisplay::createFrom(MeasureType type, const MeasureValue& value)
{
    switch (type) {
    case MeasureType::VertexPosition:
        return std::make_unique<MeasureDisplayVertex>(std::get<gp_Pnt>(value));
    case MeasureType::CircleCenter:
        return std::make_unique<MeasureDisplayCircleCenter>(std::get<MeasureCircle>(value));
    case MeasureType::CircleDiameter:
        return std::make_unique<MeasureDisplayCircleDiameter>(std::get<MeasureCircle>(value));
    case MeasureType::MinDistance:
    case MeasureType::CenterDistance:
        return std::make_unique<MeasureDisplayDistance>(std::get<MeasureDistance>(value));
    case MeasureType::Path:
        return std::make_unique<MeasureDisplayPath>(std::get<MeasurePath>(value));
    case MeasureType::Length:
        return std::make_unique<MeasureDisplayLength>(std::get<MeasureLength>(value));
    case MeasureType::Angle:
        return std::make_unique<MeasureDisplayAngle>(std::get<MeasureAngle>(value));
    case MeasureType::Area:
        return std::make_unique<MeasureDisplayArea>(std::get<MeasureArea>(value));
    case MeasureType::BoundingBox:
        return std::make_unique<MeasureDisplayBoundingBox>(std::get<MeasureBoundingBox>(value));
    default:
        return {};
    }
}

std::unique_ptr<IMeasureDisplay> BaseMeasureDisplay::createEmptySum(MeasureType type)
{
    switch (type) {
    case MeasureType::MinDistance:
    case MeasureType::CenterDistance:
        return std::make_unique<MeasureDisplayDistance>(Mayo::MeasureDistance{});
    case MeasureType::Angle:
        return std::make_unique<MeasureDisplayAngle>(Mayo::MeasureAngle{});
    case MeasureType::Length:
        return std::make_unique<MeasureDisplayLength>(Mayo::MeasureLength{});
    case MeasureType::Area:
        return std::make_unique<MeasureDisplayArea>(Mayo::MeasureArea{});
    default:
        return {};
    }
}

void BaseMeasureDisplay::adaptGraphics(const OccHandle<Graphic3d_GraphicDriver>& driver)
{
    const auto openGlDriver = OccHandle<OpenGl_GraphicDriver>::DownCast(driver);
    const auto openGlContext = openGlDriver ? openGlDriver->GetSharedContext() : nullptr;
    if (!openGlContext)
        return;

    const bool useVbo = openGlContext->ToUseVbo();
    for (int i = 0; i < this->graphicsObjectsCount(); ++i) {
        auto gfxText = OccHandle<AIS_TextLabel>::DownCast(this->graphicsObjectAt(i));
        if (gfxText) {
            // NOTE
            // Usage of Aspect_TODT_SUBTITLE is causing a crash when VBO are not available(eg because
            // of too old OpenGL version)
            gfxText->SetDisplayType(useVbo ? Aspect_TODT_SUBTITLE : Aspect_TODT_NORMAL);
            gfxText->SetColor(useVbo ? Quantity_NOC_WHITE : Quantity_NOC_BLACK);
            gfxText->SetTransparency(useVbo ? 0.2 : 0.);
        }
    }
}

void BaseMeasureDisplay::sumAdd(const IMeasureDisplay& /*other*/)
{
    ++m_sumCount;
}

std::string_view BaseMeasureDisplay::sumTextOr(std::string_view singleItemText) const
{
    return m_sumCount > 1 ? MeasureDisplayI18N::textIdTr("Sum") : singleItemText;
}

std::string BaseMeasureDisplay::text(const gp_Pnt& pnt, const MeasureDisplayConfig& config)
{
    auto trPntX = UnitSystem::translateLength(pnt.X() * Quantity_Millimeter, config.lengthUnit);
    auto trPntY = UnitSystem::translateLength(pnt.Y() * Quantity_Millimeter, config.lengthUnit);
    auto trPntZ = UnitSystem::translateLength(pnt.Z() * Quantity_Millimeter, config.lengthUnit);
    const std::string str = fmt::format(
        MeasureDisplayI18N::textIdTr("(<font color=\"#FF5500\">X</font>{0} "
                                     "<font color=\"#55FF00\">Y</font>{1} "
                                     "<font color=\"#0077FF\">Z</font>{2}){3}"),
        text(trPntX, config), text(trPntY, config), text(trPntZ, config),
        trPntX.strUnit
    );
    return str;
}

std::string BaseMeasureDisplay::text(double value, const MeasureDisplayConfig& config)
{
    return to_stdString(value, config.doubleToStringOptions);
}

std::string BaseMeasureDisplay::graphicsText(const gp_Pnt& pnt, const MeasureDisplayConfig& config)
{
    const std::string BaseMeasureDisplay = fmt::format(
        MeasureDisplayI18N::textIdTr(" X{0} Y{1} Z{2}"),
        text(UnitSystem::translateLength(pnt.X() * Quantity_Millimeter, config.lengthUnit), config),
        text(UnitSystem::translateLength(pnt.Y() * Quantity_Millimeter, config.lengthUnit), config),
        text(UnitSystem::translateLength(pnt.Z() * Quantity_Millimeter, config.lengthUnit), config)
    );
    return BaseMeasureDisplay;
}

void BaseMeasureDisplay::adaptScale(const OccHandle<AIS_TextLabel>& gfxText, const MeasureDisplayConfig& config)
{
    static const Prs3d_TextAspect defaultTextAspect;
    gfxText->SetHeight(defaultTextAspect.Height() * config.devicePixelRatio);
}

void BaseMeasureDisplay::setTextLabel(OccHandle<AIS_TextLabel> textLabel, const std::string& str)
{
    TCollection_ExtendedString extStr = to_OccExtString(" " + str + " ");
    extStr.ChangeAll(0x00A0, 0x0020); // no-break space
    extStr.ChangeAll(0x202F, 0x0020); // narrow NBSP
    extStr.ChangeAll(0x2009, 0x0020); // thin space
    textLabel->SetText(extStr);
}

void BaseMeasureDisplay::applyGraphicsDefaults(IMeasureDisplay* measureDisplay)
{
    for (int i = 0; i < measureDisplay->graphicsObjectsCount(); ++i) {
        auto gfxObject = measureDisplay->graphicsObjectAt(i);
        gfxObject->SetZLayer(Graphic3d_ZLayerId_Topmost);
        auto gfxText = OccHandle<AIS_TextLabel>::DownCast(gfxObject);
        if (gfxText) {
            gfxText->SetDisplayType(Aspect_TODT_SUBTITLE);
            gfxText->SetColorSubTitle(Quantity_NOC_BLACK);
            gfxText->SetColor(Quantity_NOC_WHITE);
            gfxText->SetTransparency(0.2);
        }
        else {
            gfxObject->SetColor(Quantity_NOC_BLACK);
        }
    }
}

// --
// -- Vertex
// --

MeasureDisplayVertex::MeasureDisplayVertex(const gp_Pnt& pnt)
    : m_pnt(pnt)
{
    m_gfxText->SetPosition(pnt);
    BaseMeasureDisplay::applyGraphicsDefaults(this);
}

void MeasureDisplayVertex::update(const MeasureDisplayConfig& config)
{
    this->setText(BaseMeasureDisplay::text(m_pnt, config));
    BaseMeasureDisplay::setTextLabel(m_gfxText, graphicsText(m_pnt, config));
    BaseMeasureDisplay::adaptScale(m_gfxText, config);
}

GraphicsObjectPtr MeasureDisplayVertex::graphicsObjectAt(int i) const
{
    return i == 0 ? m_gfxText : GraphicsObjectPtr{};
}

// --
// -- CircleCenter
// --

MeasureDisplayCircleCenter::MeasureDisplayCircleCenter(const MeasureCircle& circle)
    : m_circle(circle.value),
      m_gfxPoint(new AIS_Point(makeOccHandle<Geom_CartesianPoint>(m_circle.Location())))
{
    m_gfxText->SetPosition(m_circle.Location());
    if (circle.isArc)
        m_gfxCircle = new AIS_Circle(makeOccHandle<Geom_Circle>(m_circle));

    BaseMeasureDisplay::applyGraphicsDefaults(this);
    // BEWARE LineAspect() is created indirectly by SetColor() call in applyGraphicsDefaults() function
    if (m_gfxCircle)
        m_gfxCircle->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
}

void MeasureDisplayCircleCenter::update(const MeasureDisplayConfig& config)
{
    this->setText(BaseMeasureDisplay::text(m_circle.Location(), config));
    BaseMeasureDisplay::setTextLabel(m_gfxText, graphicsText(m_circle.Location(), config));
    BaseMeasureDisplay::adaptScale(m_gfxText, config);
}

int MeasureDisplayCircleCenter::graphicsObjectsCount() const
{
    return m_gfxCircle ? 3 : 2;
}

GraphicsObjectPtr MeasureDisplayCircleCenter::graphicsObjectAt(int i) const
{
    switch (i) {
    case 0: return m_gfxPoint;
    case 1: return m_gfxText;
    case 2: return m_gfxCircle;
    }
    return GraphicsObjectPtr{};
}

// --
// -- CircleDiameter
// --

MeasureDisplayCircleDiameter::MeasureDisplayCircleDiameter(const MeasureCircle& circle)
    : m_circle(circle.value),
      m_gfxCircle(new AIS_Circle(makeOccHandle<Geom_Circle>(m_circle)))
{
    const gp_Pnt otherPntAnchor = diameterOpposedPnt(circle.pntAnchor, m_circle);
    m_gfxDiameter = new AIS_Line(
        makeOccHandle<Geom_CartesianPoint>(circle.pntAnchor),
        makeOccHandle<Geom_CartesianPoint>(otherPntAnchor)
    );
    m_gfxDiameter->SetWidth(2.5);
    m_gfxDiameter->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);

    m_gfxDiameterText->SetPosition(m_circle.Location());

    BaseMeasureDisplay::applyGraphicsDefaults(this);
    // BEWARE LineAspect() is created indirectly by SetColor() call in applyGraphicsDefaults() function
    m_gfxCircle->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
}

void MeasureDisplayCircleDiameter::update(const MeasureDisplayConfig& config)
{
    const QuantityLength diameter = 2 * m_circle.Radius() * Quantity_Millimeter;
    const auto trDiameter = UnitSystem::translateLength(diameter, config.lengthUnit);
    const auto strDiameter = BaseMeasureDisplay::text(trDiameter, config);
    this->setText(fmt::format(
        MeasureDisplayI18N::textIdTr("Diameter: {0}{1}"), strDiameter, trDiameter.strUnit
    ));

    BaseMeasureDisplay::setTextLabel(m_gfxDiameterText, fmt::format(MeasureDisplayI18N::textIdTr("Ø{0}"), strDiameter));
    BaseMeasureDisplay::adaptScale(m_gfxDiameterText, config);
}

GraphicsObjectPtr MeasureDisplayCircleDiameter::graphicsObjectAt(int i) const
{
    switch (i) {
    case 0: return m_gfxCircle;
    case 1: return m_gfxDiameter;
    case 2: return m_gfxDiameterText;
    }

    return {};
}

gp_Pnt MeasureDisplayCircleDiameter::diameterOpposedPnt(const gp_Pnt& pntOnCircle, const gp_Circ& circ)
{
    return pntOnCircle.Translated(2 * gp_Vec{ pntOnCircle, circ.Location() });
}

// --
// -- Distance
// --

MeasureDisplayDistance::MeasureDisplayDistance(const MeasureDistance& dist)
    : m_dist(dist),
      m_gfxPnt1(new AIS_Point(makeOccHandle<Geom_CartesianPoint>(dist.pnt1))),
      m_gfxPnt2(new AIS_Point(makeOccHandle<Geom_CartesianPoint>(dist.pnt2)))
{
    // A zero-length line has no direction: AIS_Line's presentation would throw a gp_Dir
    // "zero norm" error, eg when measuring an edge against a face it bounds
    if (dist.pnt1.Distance(dist.pnt2) > Precision::Confusion()) {
        m_gfxLength = new AIS_Line(
            makeOccHandle<Geom_CartesianPoint>(dist.pnt1),
            makeOccHandle<Geom_CartesianPoint>(dist.pnt2));
        m_gfxLength->SetWidth(2.5);
        m_gfxLength->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
    }

    m_gfxDistText->SetPosition(dist.pnt1.Translated(gp_Vec(dist.pnt1, dist.pnt2) / 2.));

    const double dx = std::abs(dist.pnt2.X() - dist.pnt1.X());
    const double dy = std::abs(dist.pnt2.Y() - dist.pnt1.Y());
    const double dz = std::abs(dist.pnt2.Z() - dist.pnt1.Z());
    const int axisCount =
            (dx > axisComponentTolerance ? 1 : 0)
            + (dy > axisComponentTolerance ? 1 : 0)
            + (dz > axisComponentTolerance ? 1 : 0);
    const gp_Pnt afterX{ dist.pnt2.X(), dist.pnt1.Y(), dist.pnt1.Z() };
    const gp_Pnt afterXY{ dist.pnt2.X(), dist.pnt2.Y(), dist.pnt1.Z() };
    // One non-zero axis is already the dotted line. Two axes are a right triangle in that plane;
    // three axes are the step whose length satisfies A² = ΔX² + ΔY² + ΔZ².
    const auto addLeg = [&](
            double length,
            const gp_Pnt& from,
            const gp_Pnt& to,
            OccHandle<AIS_Line>& line,
            OccHandle<AIS_TextLabel>& text)
    {
        if (axisCount < 2 || length <= axisComponentTolerance)
            return;

        line = new AIS_Line(
            makeOccHandle<Geom_CartesianPoint>(from),
            makeOccHandle<Geom_CartesianPoint>(to));
        line->SetWidth(2.5);
        text = new AIS_TextLabel;
        text->SetPosition(from.Translated(gp_Vec(from, to) / 2.));
    };
    addLeg(dx, dist.pnt1, afterX, m_gfxDeltaX, m_gfxDeltaXText);
    addLeg(dy, afterX, afterXY, m_gfxDeltaY, m_gfxDeltaYText);
    addLeg(dz, afterXY, dist.pnt2, m_gfxDeltaZ, m_gfxDeltaZText);

    const auto addGfxObject = [&](const GraphicsObjectPtr& object) {
        if (object)
            m_gfxObjects.push_back(object);
    };
    addGfxObject(m_gfxDistText);
    addGfxObject(m_gfxPnt1);
    addGfxObject(m_gfxPnt2);
    addGfxObject(m_gfxLength);
    addGfxObject(m_gfxDeltaX);
    addGfxObject(m_gfxDeltaXText);
    addGfxObject(m_gfxDeltaY);
    addGfxObject(m_gfxDeltaYText);
    addGfxObject(m_gfxDeltaZ);
    addGfxObject(m_gfxDeltaZText);

    BaseMeasureDisplay::applyGraphicsDefaults(this);
    const auto colorLeg = [](const OccHandle<AIS_Line>& line, const Quantity_Color& color) {
        if (!line)
            return;

        line->SetColor(color);
        line->SetWidth(2.5);
        line->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_SOLID);
    };
    colorLeg(m_gfxDeltaX, axisColorX());
    colorLeg(m_gfxDeltaY, axisColorY());
    colorLeg(m_gfxDeltaZ, axisColorZ());
}

void MeasureDisplayDistance::update(const MeasureDisplayConfig& config)
{
    const auto trLength = UnitSystem::translateLength(m_dist.value, config.lengthUnit);
    const auto strLength = BaseMeasureDisplay::text(trLength, config);
    auto fnStrDistanceType = [](MeasureDistance::Type distType) -> std::string_view {
        switch(distType) {
        case MeasureDistance::Type::Mininmum:
            return "Min Distance";
        case MeasureDistance::Type::CenterToCenter:
            return "Distance";
        default:
            return "Distance";
        }
    };

    const auto componentText = [&](double deltaMm) -> std::string {
        if (std::abs(deltaMm) <= axisComponentTolerance)
            return {};

        const auto tr = UnitSystem::translateLength(std::abs(deltaMm) * Quantity_Millimeter, config.lengthUnit);
        const std::string str = BaseMeasureDisplay::text(tr, config);
        if (str == "0")
            return {};

        return str;
    };
    const auto setComponentLabel = [&](
            const OccHandle<AIS_TextLabel>& label, std::string_view prefix, double deltaMm)
    {
        if (!label)
            return;

        const std::string str = componentText(deltaMm);
        if (str.empty()) {
            label->SetText(TCollection_ExtendedString());
            return;
        }

        BaseMeasureDisplay::setTextLabel(label, fmt::format("{} {}", prefix, str));
        BaseMeasureDisplay::adaptScale(label, config);
    };

    if (this->sumCount() > 1) {
        this->setText(fmt::format(
            MeasureDisplayI18N::textIdTr("{0}: {1}{2}"), this->sumTextOr({}), strLength, trLength.strUnit
        ));
    }
    else {
        std::string axisLines;
        const auto appendAxis = [&](const char* coloredName, double deltaMm) {
            const std::string str = componentText(deltaMm);
            if (str.empty())
                return;

            const auto tr = UnitSystem::translateLength(
                        std::abs(deltaMm) * Quantity_Millimeter, config.lengthUnit);
            axisLines += fmt::format(
                        MeasureDisplayI18N::textIdTr("<br>{0}: {1}{2}"), coloredName, str, tr.strUnit);
        };
        appendAxis(axisLabelX, m_dist.pnt2.X() - m_dist.pnt1.X());
        appendAxis(axisLabelY, m_dist.pnt2.Y() - m_dist.pnt1.Y());
        appendAxis(axisLabelZ, m_dist.pnt2.Z() - m_dist.pnt1.Z());

        std::string unitAndAxes = trLength.strUnit;
        unitAndAxes += axisLines;
        this->setText(fmt::format(
            MeasureDisplayI18N::textIdTr("{0}: {1}{2}<br>Point1: {3}<br>Point2: {4}"),
            fnStrDistanceType(m_dist.type),
            strLength,
            unitAndAxes,
            BaseMeasureDisplay::text(m_dist.pnt1, config),
            BaseMeasureDisplay::text(m_dist.pnt2, config)
        ));
    }

    BaseMeasureDisplay::setTextLabel(m_gfxDistText, strLength);
    BaseMeasureDisplay::adaptScale(m_gfxDistText, config);
    setComponentLabel(m_gfxDeltaXText, "X", m_dist.pnt2.X() - m_dist.pnt1.X());
    setComponentLabel(m_gfxDeltaYText, "Y", m_dist.pnt2.Y() - m_dist.pnt1.Y());
    setComponentLabel(m_gfxDeltaZText, "Z", m_dist.pnt2.Z() - m_dist.pnt1.Z());
}

int MeasureDisplayDistance::graphicsObjectsCount() const
{
    return static_cast<int>(m_gfxObjects.size());
}

GraphicsObjectPtr MeasureDisplayDistance::graphicsObjectAt(int i) const
{
    if (i < 0 || i >= static_cast<int>(m_gfxObjects.size()))
        return {};

    return m_gfxObjects[static_cast<size_t>(i)];
}

void MeasureDisplayDistance::sumAdd(const IMeasureDisplay& other)
{
    const auto& otherDist = dynamic_cast<const MeasureDisplayDistance&>(other);
    m_dist.value += otherDist.m_dist.value;
    BaseMeasureDisplay::sumAdd(other);
}

// --
// -- Path
// --

MeasureDisplayPath::MeasureDisplayPath(const MeasurePath& path)
    : m_path(path)
{
    const std::vector<gp_Pnt>& points = m_path.points;
    if (points.empty())
        return;

    for (const gp_Pnt& pnt : points) {
        m_gfxObjects.push_back(new AIS_Point(makeOccHandle<Geom_CartesianPoint>(pnt)));
    }

    // The first click only marks that point. Segment lines and labels start at the second.
    if (points.size() < 2) {
        BaseMeasureDisplay::applyGraphicsDefaults(this);
        return;
    }

    for (size_t i = 1; i < points.size(); ++i) {
        const gp_Pnt& from = points[i - 1];
        const gp_Pnt& to = points[i];
        if (from.Distance(to) <= Precision::Confusion())
            continue;

        auto line = OccHandle<AIS_Line>(new AIS_Line(
            makeOccHandle<Geom_CartesianPoint>(from),
            makeOccHandle<Geom_CartesianPoint>(to)));
        line->SetWidth(2.5);
        line->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
        m_gfxObjects.push_back(line);
    }

    const gp_Pnt& prev = points[points.size() - 2];
    const gp_Pnt& curr = points.back();
    m_gfxSegmentText->SetPosition(prev.Translated(gp_Vec(prev, curr) / 2.));
    m_gfxObjects.push_back(m_gfxSegmentText);

    const auto addLegs = [&](
            const gp_Pnt& from,
            const gp_Pnt& to,
            OccHandle<AIS_Line>& lineX,
            OccHandle<AIS_Line>& lineY,
            OccHandle<AIS_Line>& lineZ,
            OccHandle<AIS_TextLabel>& textX,
            OccHandle<AIS_TextLabel>& textY,
            OccHandle<AIS_TextLabel>& textZ)
    {
        const double dx = std::abs(to.X() - from.X());
        const double dy = std::abs(to.Y() - from.Y());
        const double dz = std::abs(to.Z() - from.Z());
        const int axisCount =
                (dx > axisComponentTolerance ? 1 : 0)
                + (dy > axisComponentTolerance ? 1 : 0)
                + (dz > axisComponentTolerance ? 1 : 0);
        const gp_Pnt afterX{ to.X(), from.Y(), from.Z() };
        const gp_Pnt afterXY{ to.X(), to.Y(), from.Z() };
        const auto addLeg = [&](
                double length,
                const gp_Pnt& legFrom,
                const gp_Pnt& legTo,
                OccHandle<AIS_Line>& line,
                OccHandle<AIS_TextLabel>& text)
        {
            if (axisCount < 2 || length <= axisComponentTolerance)
                return;

            line = new AIS_Line(
                makeOccHandle<Geom_CartesianPoint>(legFrom),
                makeOccHandle<Geom_CartesianPoint>(legTo));
            line->SetWidth(2.5);
            text = new AIS_TextLabel;
            text->SetPosition(legFrom.Translated(gp_Vec(legFrom, legTo) / 2.));
        };
        addLeg(dx, from, afterX, lineX, textX);
        addLeg(dy, afterX, afterXY, lineY, textY);
        addLeg(dz, afterXY, to, lineZ, textZ);
    };
    addLegs(
        prev, curr,
        m_gfxSegmentX, m_gfxSegmentY, m_gfxSegmentZ,
        m_gfxSegmentXText, m_gfxSegmentYText, m_gfxSegmentZText);

    // One segment's axis steps are the from-start steps. A longer path draws the
    // coordinate deltas from the first point separately; its total label is the
    // path length, so there is no straight line from the start to the current point.
    if (points.size() >= 3) {
        m_gfxPathText = new AIS_TextLabel;
        m_gfxPathText->SetPosition(curr);
        m_gfxObjects.push_back(m_gfxPathText);
        addLegs(
            points.front(), curr,
            m_gfxFromStartX, m_gfxFromStartY, m_gfxFromStartZ,
            m_gfxFromStartXText, m_gfxFromStartYText, m_gfxFromStartZText);
    }

    const auto addGfxObject = [&](const GraphicsObjectPtr& object) {
        if (object)
            m_gfxObjects.push_back(object);
    };
    addGfxObject(m_gfxSegmentX);
    addGfxObject(m_gfxSegmentXText);
    addGfxObject(m_gfxSegmentY);
    addGfxObject(m_gfxSegmentYText);
    addGfxObject(m_gfxSegmentZ);
    addGfxObject(m_gfxSegmentZText);
    addGfxObject(m_gfxFromStartX);
    addGfxObject(m_gfxFromStartXText);
    addGfxObject(m_gfxFromStartY);
    addGfxObject(m_gfxFromStartYText);
    addGfxObject(m_gfxFromStartZ);
    addGfxObject(m_gfxFromStartZText);

    BaseMeasureDisplay::applyGraphicsDefaults(this);
    const auto colorLeg = [](const OccHandle<AIS_Line>& line, const Quantity_Color& color) {
        if (!line)
            return;

        line->SetColor(color);
        line->SetWidth(2.5);
        line->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_SOLID);
    };
    colorLeg(m_gfxSegmentX, axisColorX());
    colorLeg(m_gfxSegmentY, axisColorY());
    colorLeg(m_gfxSegmentZ, axisColorZ());
    colorLeg(m_gfxFromStartX, axisColorX());
    colorLeg(m_gfxFromStartY, axisColorY());
    colorLeg(m_gfxFromStartZ, axisColorZ());
}

void MeasureDisplayPath::update(const MeasureDisplayConfig& config)
{
    const std::vector<gp_Pnt>& points = m_path.points;
    if (points.size() < 2)
        return;

    const gp_Pnt& start = points.front();
    const gp_Pnt& prev = points[points.size() - 2];
    const gp_Pnt& curr = points.back();

    QuantityLength pathLength(0.);
    for (size_t i = 1; i < points.size(); ++i)
        pathLength += points[i - 1].Distance(points[i]) * Quantity_Millimeter;

    const QuantityLength segmentLength = prev.Distance(curr) * Quantity_Millimeter;

    const auto componentText = [&](double deltaMm) -> std::string {
        if (std::abs(deltaMm) <= axisComponentTolerance)
            return {};

        const auto tr = UnitSystem::translateLength(std::abs(deltaMm) * Quantity_Millimeter, config.lengthUnit);
        const std::string str = BaseMeasureDisplay::text(tr, config);
        if (str == "0")
            return {};

        return str;
    };
    const auto setComponentLabel = [&](
            const OccHandle<AIS_TextLabel>& label, std::string_view prefix, double deltaMm)
    {
        if (!label)
            return;

        const std::string str = componentText(deltaMm);
        if (str.empty()) {
            label->SetText(TCollection_ExtendedString());
            return;
        }

        BaseMeasureDisplay::setTextLabel(label, fmt::format("{} {}", prefix, str));
        BaseMeasureDisplay::adaptScale(label, config);
    };
    const auto groupText = [&](
            std::string_view title,
            QuantityLength length,
            const gp_Pnt& from,
            const gp_Pnt& to,
            const OccHandle<AIS_TextLabel>& labelX,
            const OccHandle<AIS_TextLabel>& labelY,
            const OccHandle<AIS_TextLabel>& labelZ) -> std::string
    {
        const auto trLength = UnitSystem::translateLength(length, config.lengthUnit);
        const auto strLength = BaseMeasureDisplay::text(trLength, config);
        std::string axisLines;
        const auto appendAxis = [&](const char* coloredName, double deltaMm) {
            const std::string str = componentText(deltaMm);
            if (str.empty())
                return;

            const auto tr = UnitSystem::translateLength(
                        std::abs(deltaMm) * Quantity_Millimeter, config.lengthUnit);
            axisLines += fmt::format(
                        MeasureDisplayI18N::textIdTr("<br>{0}: {1}{2}"), coloredName, str, tr.strUnit);
        };
        appendAxis(axisLabelX, to.X() - from.X());
        appendAxis(axisLabelY, to.Y() - from.Y());
        appendAxis(axisLabelZ, to.Z() - from.Z());
        setComponentLabel(labelX, "X", to.X() - from.X());
        setComponentLabel(labelY, "Y", to.Y() - from.Y());
        setComponentLabel(labelZ, "Z", to.Z() - from.Z());

        std::string unitAndAxes = trLength.strUnit;
        unitAndAxes += axisLines;
        return fmt::format(
            MeasureDisplayI18N::textIdTr("{0}: {1}{2}"),
            title,
            strLength,
            unitAndAxes
        );
    };

    const std::string segmentText = groupText(
        MeasureDisplayI18N::textIdTr("Segment"),
        segmentLength,
        prev,
        curr,
        m_gfxSegmentXText,
        m_gfxSegmentYText,
        m_gfxSegmentZText);
    const std::string fromStartText = groupText(
        MeasureDisplayI18N::textIdTr("From start"),
        pathLength,
        start,
        curr,
        m_gfxFromStartXText,
        m_gfxFromStartYText,
        m_gfxFromStartZText);
    this->setText(segmentText + "<br>" + fromStartText);

    const auto strSegment = BaseMeasureDisplay::text(
        UnitSystem::translateLength(segmentLength, config.lengthUnit), config);
    BaseMeasureDisplay::setTextLabel(m_gfxSegmentText, strSegment);
    BaseMeasureDisplay::adaptScale(m_gfxSegmentText, config);
    if (m_gfxPathText) {
        const auto strPath = BaseMeasureDisplay::text(
            UnitSystem::translateLength(pathLength, config.lengthUnit), config);
        BaseMeasureDisplay::setTextLabel(m_gfxPathText, strPath);
        BaseMeasureDisplay::adaptScale(m_gfxPathText, config);
    }
}

int MeasureDisplayPath::graphicsObjectsCount() const
{
    return static_cast<int>(m_gfxObjects.size());
}

GraphicsObjectPtr MeasureDisplayPath::graphicsObjectAt(int i) const
{
    if (i < 0 || i >= static_cast<int>(m_gfxObjects.size()))
        return {};

    return m_gfxObjects[static_cast<size_t>(i)];
}

// --
// -- Angle
// --

MeasureDisplayAngle::MeasureDisplayAngle(MeasureAngle angle)
    : m_angle(angle),
      m_gfxEntity1(new AIS_Line(
          makeOccHandle<Geom_CartesianPoint>(angle.pntCenter),
          makeOccHandle<Geom_CartesianPoint>(angle.pnt1))
      ),
      m_gfxEntity2(new AIS_Line(
          makeOccHandle<Geom_CartesianPoint>(angle.pntCenter),
          makeOccHandle<Geom_CartesianPoint>(angle.pnt2))
      )
{
    const gp_Vec vec1(angle.pntCenter, angle.pnt1);
    const gp_Vec vec2(angle.pntCenter, angle.pnt2);
    const gp_Dir nCircle = GeomUtils::isNull(vec1) || GeomUtils::isNull(vec2) ? gp::DZ() : gp_Dir{vec1.Crossed(vec2)};
    const gp_Dir xCircle = GeomUtils::isNull(vec1) ? gp::DX() : gp_Dir{vec1};
    const gp_Ax2 axCircle(angle.pntCenter, nCircle, xCircle);
    auto geomCircle = makeOccHandle<Geom_Circle>(axCircle, 0.8 * vec1.Magnitude());
    double param1 = ElCLib::Parameter(geomCircle->Circ(), angle.pnt1);
    double param2 = ElCLib::Parameter(geomCircle->Circ(), angle.pnt2);
    if (param1 > param2)
        std::swap(param1, param2);

    m_gfxAngle = new AIS_Circle(geomCircle, param1, param2);
    BaseMeasureDisplay::applyGraphicsDefaults(this);
    m_gfxAngle->SetWidth(2);
    m_gfxEntity1->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
    m_gfxEntity2->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
    m_gfxAngleText->SetPosition(ElCLib::Value(param1 + std::abs((param2 - param1) / 2.), geomCircle->Circ()));
}

void MeasureDisplayAngle::update(const MeasureDisplayConfig& config)
{
    const auto trAngle = UnitSystem::translateAngle(m_angle.value, config.angleUnit);
    const auto strAngle = BaseMeasureDisplay::text(trAngle, config);
    this->setText(fmt::format(
        MeasureDisplayI18N::textIdTr("{0}: {1}{2}"),
        BaseMeasureDisplay::sumTextOr(MeasureDisplayI18N::textIdTr("Angle")),
        strAngle,
        trAngle.strUnit
    ));
    BaseMeasureDisplay::setTextLabel(m_gfxAngleText, strAngle);
    BaseMeasureDisplay::adaptScale(m_gfxAngleText, config);
}

int MeasureDisplayAngle::graphicsObjectsCount() const
{
    return 4;
}

GraphicsObjectPtr MeasureDisplayAngle::graphicsObjectAt(int i) const
{
    switch (i) {
    case 0: return m_gfxAngle;
    case 1: return m_gfxEntity1;
    case 2: return m_gfxEntity2;
    case 3: return m_gfxAngleText;
    }

    return {};
}

void MeasureDisplayAngle::sumAdd(const IMeasureDisplay& other)
{
    const auto& otherAngle = dynamic_cast<const MeasureDisplayAngle&>(other);
    m_angle.value += otherAngle.m_angle.value;
    BaseMeasureDisplay::sumAdd(other);
}


// --
// -- Length
// --

MeasureDisplayLength::MeasureDisplayLength(const MeasureLength& length)
    : m_length(length)
{
    m_gfxLenText->SetPosition(length.middlePnt);
    BaseMeasureDisplay::applyGraphicsDefaults(this);
}

void MeasureDisplayLength::update(const MeasureDisplayConfig& config)
{
    const auto trLength = UnitSystem::translateLength(m_length.value, config.lengthUnit);
    const auto strLength = BaseMeasureDisplay::text(trLength, config);
    this->setText(fmt::format(
        MeasureDisplayI18N::textIdTr("{0}: {1}{2}"),
        BaseMeasureDisplay::sumTextOr(MeasureDisplayI18N::textIdTr("Length")),
        strLength,
        trLength.strUnit
    ));
    BaseMeasureDisplay::setTextLabel(m_gfxLenText, strLength);
    BaseMeasureDisplay::adaptScale(m_gfxLenText, config);
}

GraphicsObjectPtr MeasureDisplayLength::graphicsObjectAt(int i) const
{
    return i == 0 ? m_gfxLenText : GraphicsObjectPtr{};
}

void MeasureDisplayLength::sumAdd(const IMeasureDisplay& other)
{
    const auto& otherLen = dynamic_cast<const MeasureDisplayLength&>(other);
    m_length.value += otherLen.m_length.value;
    BaseMeasureDisplay::sumAdd(other);
}

// --
// -- Area
// --

MeasureDisplayArea::MeasureDisplayArea(const MeasureArea& area)
    : m_area(area)
{
    m_gfxAreaText->SetPosition(area.middlePnt);
    BaseMeasureDisplay::applyGraphicsDefaults(this);
}

void MeasureDisplayArea::update(const MeasureDisplayConfig& config)
{
    const auto trArea = UnitSystem::translateArea(m_area.value, config.areaUnit);
    const auto strArea = BaseMeasureDisplay::text(trArea, config);
    this->setText(fmt::format(
        MeasureDisplayI18N::textIdTr("{0}: {1}{2}"),
        BaseMeasureDisplay::sumTextOr(MeasureDisplayI18N::textIdTr("Area")),
        strArea,
        trArea.strUnit
    ));
    BaseMeasureDisplay::setTextLabel(m_gfxAreaText, strArea);
    BaseMeasureDisplay::adaptScale(m_gfxAreaText, config);
}

GraphicsObjectPtr MeasureDisplayArea::graphicsObjectAt(int i) const
{
    return i == 0 ? m_gfxAreaText : GraphicsObjectPtr{};
}

void MeasureDisplayArea::sumAdd(const IMeasureDisplay& other)
{
    const auto& otherArea = dynamic_cast<const MeasureDisplayArea&>(other);
    m_area.value += otherArea.m_area.value;
    BaseMeasureDisplay::sumAdd(other);
}

// --
// -- Bounding Box
// --

MeasureDisplayBoundingBox::MeasureDisplayBoundingBox(const MeasureBoundingBox& bnd)
    : m_bnd(bnd),
      m_gfxMinPoint(new AIS_Point(makeOccHandle<Geom_CartesianPoint>(bnd.cornerMin))),
      m_gfxMaxPoint(new AIS_Point(makeOccHandle<Geom_CartesianPoint>(bnd.cornerMax)))
{

    const TopoDS_Shape shapeBox = BRepPrimAPI_MakeBox(bnd.cornerMin, bnd.cornerMax);
    m_gfxBox = makeOccHandle<AIS_Shape>(shapeBox);
    m_gfxBox->SetDisplayMode(AIS_Shaded);
    m_gfxBox->SetTransparency(0.85);
    m_gfxBox->Attributes()->SetFaceBoundaryDraw(true);
    m_gfxBox->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect({}, Aspect_TOL_DOT, 1.));

    const double diffX = bnd.cornerMax.X() - bnd.cornerMin.X();
    const double diffY = bnd.cornerMax.Y() - bnd.cornerMin.Y();
    const double diffZ = bnd.cornerMax.Z() - bnd.cornerMin.Z();
    m_gfxXLengthText->SetPosition(bnd.cornerMin.Translated((diffX / 2.) * gp_Vec{1, 0, 0}));
    m_gfxYLengthText->SetPosition(bnd.cornerMin.Translated((diffY / 2.) * gp_Vec{0, 1, 0}));
    m_gfxZLengthText->SetPosition(bnd.cornerMin.Translated((diffZ / 2.) * gp_Vec{0, 0, 1}));

    BaseMeasureDisplay::applyGraphicsDefaults(this);
    m_gfxBox->SetColor(Quantity_NOC_BEIGE);
    m_gfxBox->SetZLayer(Graphic3d_ZLayerId_Default);
}

void MeasureDisplayBoundingBox::update(const MeasureDisplayConfig& config)
{
    const auto trXLength = UnitSystem::translateLength(m_bnd.xLength, config.lengthUnit);
    const auto trYLength = UnitSystem::translateLength(m_bnd.yLength, config.lengthUnit);
    const auto trZLength = UnitSystem::translateLength(m_bnd.zLength, config.lengthUnit);
    const auto trVolume = UnitSystem::translateVolume(m_bnd.volume, config.volumeUnit);
    this->setText(fmt::format(
        MeasureDisplayI18N::textIdTr(
            "Min point: {0}<br>Max point: {1}<br>"
            "Size: {2} x {3} x {4}{5}<br>"
            "Volume: {6}{7}"
        ),
        BaseMeasureDisplay::text(m_bnd.cornerMin, config),
        BaseMeasureDisplay::text(m_bnd.cornerMax, config),
        BaseMeasureDisplay::text(trXLength, config),
        BaseMeasureDisplay::text(trYLength, config),
        BaseMeasureDisplay::text(trZLength, config),
        trXLength.strUnit,
        BaseMeasureDisplay::text(trVolume, config),
        trVolume.strUnit
    ));

    BaseMeasureDisplay::setTextLabel(m_gfxXLengthText, BaseMeasureDisplay::text(trXLength, config));
    BaseMeasureDisplay::setTextLabel(m_gfxYLengthText, BaseMeasureDisplay::text(trYLength, config));
    BaseMeasureDisplay::setTextLabel(m_gfxZLengthText, BaseMeasureDisplay::text(trZLength, config));
    BaseMeasureDisplay::adaptScale(m_gfxXLengthText, config);
    BaseMeasureDisplay::adaptScale(m_gfxYLengthText, config);
    BaseMeasureDisplay::adaptScale(m_gfxZLengthText, config);
}

GraphicsObjectPtr MeasureDisplayBoundingBox::graphicsObjectAt(int i) const
{
    switch (i) {
    case 0: return m_gfxMinPoint;
    case 1: return m_gfxMaxPoint;
    case 2: return m_gfxBox;
    case 3: return m_gfxXLengthText;
    case 4: return m_gfxYLengthText;
    case 5: return m_gfxZLengthText;
    }

    return {};
}

} // namespace Mayo
