/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "measure_display.h"

#include "../base/geom_utils.h"
#include "../base/occ_handle.h"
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

#include <fmt/format.h>
#include <cmath>
#include <utility>

namespace Mayo {

namespace {

constexpr std::string_view strRedColor   = "#ff8a80";
constexpr std::string_view strGreenColor = "#7ee787";
constexpr std::string_view strBlueColor  = "#6cb6ff";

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
    return m_sumCount > 1 ? textIdTr("Sum") : singleItemText;
}

std::string BaseMeasureDisplay::text(const gp_Pnt& pnt, const MeasureDisplayConfig& config)
{
    auto trPntX = UnitSystem::translateLength(pnt.X() * Quantity_Millimeter, config.lengthUnit);
    auto trPntY = UnitSystem::translateLength(pnt.Y() * Quantity_Millimeter, config.lengthUnit);
    auto trPntZ = UnitSystem::translateLength(pnt.Z() * Quantity_Millimeter, config.lengthUnit);
    const std::string str = fmt::format(
        textIdTr(
            "(<font color=\"{0}\"><tt> {1} </tt></font> "
            "<font color=\"{2}\"><tt>{3} </tt></font> "
            "<font color=\"{4}\"><tt>{5} </tt></font>) {6}"
        ),
        strRedColor,   text(trPntX, config),
        strGreenColor, text(trPntY, config),
        strBlueColor,  text(trPntZ, config),
        trPntX.strUnit
    );
    return str;
}

std::string BaseMeasureDisplay::text(double value, const MeasureDisplayConfig& config)
{
    return to_stdString(value, config.doubleToStringOptions);
}

std::string BaseMeasureDisplay::text(
        std::string_view strLabel,
        const UnitSystem::TranslateResult& trQty,
        const MeasureDisplayConfig& config
    )
{
    const std::string strValue = BaseMeasureDisplay::text(trQty, config);
    return fmt::format(textIdTr("{0}: <tt>{1}</tt> {2}"), strLabel, strValue, trQty.strUnit);
}

std::string BaseMeasureDisplay::graphicsText(const gp_Pnt& pnt, const MeasureDisplayConfig& config)
{
    const std::string BaseMeasureDisplay = fmt::format(
        textIdTr(" X{0} Y{1} Z{2}"),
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
            if (!gfxObject->HasColor())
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
    this->setText(BaseMeasureDisplay::text(textIdTr("Diameter"), trDiameter, config));

    const auto strDiameter = BaseMeasureDisplay::text(trDiameter, config);
    BaseMeasureDisplay::setTextLabel(
        m_gfxDiameterText, fmt::format(textIdTr("Ø{0}"), strDiameter)
    );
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
    BaseMeasureDisplay::applyGraphicsDefaults(this);

    const gp_Pnt& p1 = dist.pnt1;
    const gp_Pnt& p2 = dist.pnt2;

    // A zero-length line has no direction: AIS_Line's presentation would throw a gp_Dir
    // "zero norm" error, eg when measuring an edge against a face it bounds
    if (p1.Distance(p2) > Precision::Confusion()) {
        auto makeGfxDist = [](const gp_Pnt& p1, const gp_Pnt& p2, const Quantity_Color& color) {
            auto gfxDist = makeOccHandle<AIS_Line>(
                makeOccHandle<Geom_CartesianPoint>(p1),
                makeOccHandle<Geom_CartesianPoint>(p2)
            );
            gfxDist->SetWidth(2.5);
            gfxDist->SetColor(color);
            gfxDist->Attributes()->LineAspect()->SetTypeOfLine(Aspect_TOL_DOT);
            return gfxDist;
        };

        const gp_Vec diffX{p2.X() - p1.X(), 0., 0. };
        const gp_Pnt p1X = p1.Translated(diffX);
        if (!GeomUtils::isNull(diffX))
            m_gfxDistLines.push_back(makeGfxDist(p1, p1X, Quantity_NOC_RED1));

        const gp_Vec diffY{0., p2.Y() - p1.Y(), 0. };
        const gp_Pnt p1XY = p1X.Translated(diffY);
        if (!GeomUtils::isNull(diffY))
            m_gfxDistLines.push_back(makeGfxDist(p1X, p1XY, Quantity_NOC_GREEN1));

        const gp_Vec diffZ{0., 0., p2.Z() - p1.Z() };
        if (!GeomUtils::isNull(diffZ))
            m_gfxDistLines.push_back(makeGfxDist(p1XY, p2, Quantity_NOC_BLUE1));

        if (m_gfxDistLines.size() > 1)
            m_gfxDistLines.push_back(makeGfxDist(p1, p2, Quantity_NOC_BLACK));
    }

    BaseMeasureDisplay::applyGraphicsDefaults(this);
    m_gfxDistText->SetPosition(p1.Translated(gp_Vec{p1, p2} / 2.));
}

void MeasureDisplayDistance::update(const MeasureDisplayConfig& config)
{
    const auto trDist = UnitSystem::translateLength(m_dist.value, config.lengthUnit);
    const auto textDist = BaseMeasureDisplay::text(trDist, config);
    if (this->sumCount() > 1) {
        this->setText(BaseMeasureDisplay::text(this->sumTextOr({}), trDist, config));
    }
    else {
        this->setText(fmt::format(
            textIdTr(
                "{0}"
                "<table>"
                "<tr><td>Delta:</td> <td>{1}</td></tr>"
                "<tr><td>Point1:</td> <td>{2}</td></tr>"
                "<tr><td>Point2:</td> <td>{3}</td></tr>"
                "</table>"
            ),
            BaseMeasureDisplay::text(textIdTr("Distance"), trDist, config),
            BaseMeasureDisplay::text(gp_Vec{m_dist.pnt1, m_dist.pnt2}.XYZ(), config),
            BaseMeasureDisplay::text(m_dist.pnt1, config),
            BaseMeasureDisplay::text(m_dist.pnt2, config)
        ));
    }

    BaseMeasureDisplay::setTextLabel(m_gfxDistText, textDist);
    BaseMeasureDisplay::adaptScale(m_gfxDistText, config);
}

int MeasureDisplayDistance::graphicsObjectsCount() const
{
    return 3 + static_cast<int>(m_gfxDistLines.size());
}

GraphicsObjectPtr MeasureDisplayDistance::graphicsObjectAt(int i) const
{
    switch (i) {
    case 0: return m_gfxDistText;
    case 1: return m_gfxPnt1;
    case 2: return m_gfxPnt2;
    }

    if (i > 2 && (i - 3 < m_gfxDistLines.size()))
        return m_gfxDistLines.at(i - 3);

    return {};
}

void MeasureDisplayDistance::sumAdd(const IMeasureDisplay& other)
{
    const auto& otherDist = dynamic_cast<const MeasureDisplayDistance&>(other);
    m_dist.value += otherDist.m_dist.value;
    BaseMeasureDisplay::sumAdd(other);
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
    const auto strLabel = BaseMeasureDisplay::sumTextOr(textIdTr("Angle"));
    const auto trAngle = UnitSystem::translateAngle(m_angle.value, config.angleUnit);
    this->setText(BaseMeasureDisplay::text(strLabel, trAngle, config));
    BaseMeasureDisplay::setTextLabel(m_gfxAngleText, BaseMeasureDisplay::text(trAngle, config));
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
    const auto strLabel = BaseMeasureDisplay::sumTextOr(textIdTr("Length"));
    const auto trLength = UnitSystem::translateLength(m_length.value, config.lengthUnit);
    this->setText(BaseMeasureDisplay::text(strLabel, trLength, config));
    BaseMeasureDisplay::setTextLabel(m_gfxLenText, BaseMeasureDisplay::text(trLength, config));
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
    const auto strLabel = BaseMeasureDisplay::sumTextOr(textIdTr("Area"));
    const auto trArea = UnitSystem::translateArea(m_area.value, config.areaUnit);
    this->setText(BaseMeasureDisplay::text(strLabel, trArea, config));
    BaseMeasureDisplay::setTextLabel(m_gfxAreaText, BaseMeasureDisplay::text(trArea, config));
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
    const auto strSizeValue = fmt::format(
        textIdTr(
            "<font color=\"{0}\"><tt>{1} </tt></font>×"
            "<font color=\"{2}\"><tt> {3} </tt></font>×"
            "<font color=\"{4}\"><tt> {5} </tt></font>"
        ),
        strRedColor,   BaseMeasureDisplay::text(trXLength, config),
        strGreenColor, BaseMeasureDisplay::text(trYLength, config),
        strBlueColor,  BaseMeasureDisplay::text(trZLength, config)
    );
    this->setText(fmt::format(
        textIdTr(
            "<table>"
            "<tr> <td>Min point:</td> <td><tt>{0}</tt></td>     </tr>"
            "<tr> <td>Max point:</td> <td><tt>{1}</tt></td>     </tr>"
            "<tr> <td>Size:</td>      <td>{2}{3}</td>           </tr>"
            "<tr> <td>Volume:</td>    <td><tt>{4} </tt>{5}</td> </tr>"
            "</table>"
        ),
        BaseMeasureDisplay::text(m_bnd.cornerMin, config),
        BaseMeasureDisplay::text(m_bnd.cornerMax, config),
        strSizeValue, trXLength.strUnit,
        BaseMeasureDisplay::text(trVolume, config), trVolume.strUnit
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
