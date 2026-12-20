/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "test_measure.h"

#include "qttest_utils.h"
#include "../src/base/application.h"
#include "../src/base/geom_utils.h"
#include "../src/base/math_const.h"
#include "../src/base/task_progress.h"
#include "../src/base/unit_system.h"
#include "../src/io_occ/io_occ_stl.h"
#include "../src/measure/measure_display.h"
#include "../src/measure/measure_tool_brep.h"

#include <BRep_Builder.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <Geom_BSplineCurve.hxx>
#include <GeomConvert_ApproxCurve.hxx>
#include <GC_MakeCircle.hxx>
#include <GC_MakeEllipse.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>

#include <QtCore/QtDebug>
#include <cmath>

namespace Mayo {

namespace {

bool compareCircle(const gp_Circ& lhs, const gp_Circ& rhs, double tolerance = Precision::Confusion())
{
    return GeomUtils::equal(lhs.Location(), rhs.Location(), tolerance)
            && GeomUtils::equal(lhs.Axis().Direction(), rhs.Axis().Direction(), tolerance)
            && std::abs(lhs.Radius() - rhs.Radius()) < tolerance;
}

TopoDS_Edge makePolygonEdge(const NCollection_Array1<gp_Pnt>& points)
{
    TopoDS_Edge edge;
    BRep_Builder builder;
    builder.MakeEdge(edge, new Poly_Polygon3D(points));
    return edge;
}

// Builds a degree-3 BSpline edge whose 4 control poles are all collinear, ie an edge that is
// geometrically a straight segment from p0 to p1 but represented as a non-trivial BSpline curve
// (mimics artifacts produced by some CAD importers instead of a native Geom_Line)
TopoDS_Edge makeQuasiLinearBSplineEdge(const gp_Pnt& p0, const gp_Pnt& p1)
{
    constexpr int degree = 3;
    constexpr int nbPoles = 4;

    NCollection_Array1<gp_Pnt> poles(1, nbPoles);
    for (int i = 0; i < nbPoles; ++i) {
        const double t = static_cast<double>(i) / (nbPoles - 1);
        const gp_Pnt pnt{
            p0.X() + t * (p1.X() - p0.X()),
            p0.Y() + t * (p1.Y() - p0.Y()),
            p0.Z() + t * (p1.Z() - p0.Z())
        };
        poles.SetValue(i + 1, pnt);
    }

    // Clamped knot vector: single interior span, degree-3 curve, 4 poles
    NCollection_Array1<double> knots(1, 2);
    knots.SetValue(1, 0.);
    knots.SetValue(2, 1.);
    NCollection_Array1<int> mults(1, 2);
    mults.SetValue(1, degree + 1);
    mults.SetValue(2, degree + 1);

    return BRepBuilderAPI_MakeEdge(makeOccHandle<Geom_BSplineCurve>(poles, knots, mults, degree));
}

} // namespace

void TestMeasure::BRepVertexPosition_test()
{
    const gp_Pnt pnt(154.5, 0.87, -487.64);
    const TopoDS_Vertex vertex = BRepBuilderAPI_MakeVertex(pnt);
    const gp_Pnt pntRes = MeasureToolBRep::brepVertexPosition(vertex);
    QVERIFY(GeomUtils::equal(pntRes, pnt));
}

void TestMeasure::BRepCircle_Regular_test()
{
    const gp_Pnt pntCenter{ 75.5, 0.8, 2548.16 };
    const gp_Dir dirNormal{ 1, 1, 1 };
    const double radius = 58.;
    const GC_MakeCircle makeCircle(gp_Ax2(pntCenter, dirNormal), radius);
    const TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(makeCircle.Value(), 0, 1.57);
    const MeasureCircle circleRes = MeasureToolBRep::brepCircle(edge);
    QVERIFY(GeomUtils::equal(circleRes.pntAnchor, GeomUtils::d0(BRepAdaptor_Curve(edge), 0)));
    QVERIFY(circleRes.isArc);
    QVERIFY(compareCircle(circleRes.value, makeCircle.Value()->Circ()));
}

void TestMeasure::BRepCircle_Ellipse_test()
{
    const gp_Pnt pntCenter{ -57.4, 4487.56, 1.8 };
    const gp_Dir dirNormal{ 1, 0, 1 };
    const double radius = 95.;
    const GC_MakeEllipse makeEllipse(gp_Ax2(pntCenter, dirNormal), radius, radius);
    const TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(makeEllipse.Value(), 0, 2.27);
    const MeasureCircle circleRes = MeasureToolBRep::brepCircle(edge);
    QVERIFY(GeomUtils::equal(circleRes.pntAnchor, GeomUtils::d0(BRepAdaptor_Curve(edge), 0)));
    QVERIFY(circleRes.isArc);
    QVERIFY(compareCircle(circleRes.value, gp_Circ(gp_Ax2(pntCenter, dirNormal), radius)));
}

void TestMeasure::BRepCircle_PseudoCircle_test()
{
    const gp_Pnt pntCenter{ 41.85, 1547.27, 45.89 };
    const gp_Dir dirNormal{ 0.5, 1.25, 0.8 };
    const double radius = 25.48;
    const GC_MakeCircle makeCircle(gp_Ax2(pntCenter, dirNormal), radius);
    GeomConvert_ApproxCurve approxCircle(makeCircle.Value(), Precision::Approximation(), GeomAbs_C1, 2048, 8);
    QVERIFY(approxCircle.IsDone());
    QVERIFY(approxCircle.HasResult());
    const TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(approxCircle.Curve(), 0, 2.98);
    const MeasureCircle circleRes = MeasureToolBRep::brepCircle(edge);
    QVERIFY(GeomUtils::equal(circleRes.pntAnchor, GeomUtils::d0(BRepAdaptor_Curve(edge), 0)));
    QVERIFY(circleRes.isArc);
    QVERIFY(compareCircle(circleRes.value, makeCircle.Value()->Circ(), Precision::Approximation()));
}

void TestMeasure::BRepCircle_PolygonEdge_test()
{
    const gp_Pnt pntCenter{ 41.85, 1547.27, 45.89 };
    const double radius = 25.48;
    const int pntCount = 128;
    NCollection_Array1<gp_Pnt> points(1, pntCount);
    for (int i = 0; i < pntCount; ++i) {
        const double a = 1.5 * MathConst::pi * (static_cast<double>(i) / static_cast<double>(pntCount));
        const double x = radius * std::cos(a);
        const double y = radius * std::sin(a);
        points.ChangeValue(i + 1) = gp_Pnt{ pntCenter.X() + x, pntCenter.Y() + y, pntCenter.Z() };
    }

    const TopoDS_Edge edge = makePolygonEdge(points);
    const MeasureCircle circle = MeasureToolBRep::brepCircle(edge);
    const GC_MakeCircle makeGeomCircle(gp_Ax2(pntCenter, gp::DZ()), radius);
    QVERIFY(compareCircle(circle.value, makeGeomCircle.Value()->Circ()));
    QVERIFY(circle.isArc);
}

void TestMeasure::BRepMinDistance_TwoPoints_test()
{
    const gp_Pnt pnt1{ 41.85, 1547.27, 45.89 };
    const gp_Pnt pnt2{ -57.4, 4487.56, 1.8 };
    const TopoDS_Shape shape1 = BRepBuilderAPI_MakeVertex(pnt1);
    const TopoDS_Shape shape2 = BRepBuilderAPI_MakeVertex(pnt2);
    const MeasureDistance minDist = MeasureToolBRep::brepMinDistance(shape1, shape2);
    QVERIFY(GeomUtils::equal(minDist.pnt1, pnt1));
    QVERIFY(GeomUtils::equal(minDist.pnt2, pnt2));
    QCOMPARE(UnitSystem::millimeters(minDist.value).value, pnt1.Distance(pnt2));
}

void TestMeasure::BRepMinDistance_TwoBoxes_test()
{
    const gp_Pnt box1_min{ 5, 5, 5 };
    const gp_Pnt box1_max{ 20, 7, 7 };
    const gp_Pnt box2_min{ 40, 5, 5 };
    const gp_Pnt box2_max{ 55, 7, 7 };
    const TopoDS_Shape shape1 = BRepPrimAPI_MakeBox(box1_min, box1_max);
    const TopoDS_Shape shape2 = BRepPrimAPI_MakeBox(box2_min, box2_max);
    const MeasureDistance minDist = MeasureToolBRep::brepMinDistance(shape1, shape2);
    QCOMPARE(UnitSystem::millimeters(minDist.value).value, std::abs(box1_max.X() - box2_min.X()));
    QCOMPARE(UnitSystem::millimeters(minDist.value).value, minDist.pnt1.Distance(minDist.pnt2));
}

void TestMeasure::BRepMinDistance_TwoConfusedFaces_test()
{
    const TopoDS_Face face1 = BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()));
    const TopoDS_Face face2 = BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()));
    try {
        const MeasureDistance minDist = MeasureToolBRep::brepMinDistance(face1, face2);
        QCOMPARE(minDist.value.value(), 0.);
    } catch (const IMeasureError& err) {
        qDebug() << std::string{err.message()}.c_str();
    }
}

void TestMeasure::BRepAngle_TwoLinesIntersect_test()
{
    const TopoDS_Shape shape1 = BRepBuilderAPI_MakeEdge(gp_Lin(gp::Origin(), gp::DX()));
    const TopoDS_Shape shape2 = BRepBuilderAPI_MakeEdge(gp_Lin(gp::Origin(), gp::DY()));
    const MeasureAngle angle = MeasureToolBRep::brepAngle(shape1, shape2);
    QVERIFY(GeomUtils::equal(angle.pntCenter, gp::Origin()));
    QCOMPARE(angle.value, 90. * Quantity_Degree);
}

void TestMeasure::BRepAngle_TwoLinesParallelError_test()
{
    const TopoDS_Shape shape1 = BRepBuilderAPI_MakeEdge(gp_Lin(gp::Origin(), gp::DX()));
    const TopoDS_Shape shape2 = BRepBuilderAPI_MakeEdge(gp_Lin({ 0, 5, 5 }, gp::DX()));
    MAYO_QVERIFY_THROWS_EXCEPTION(IMeasureError, MeasureToolBRep::brepAngle(shape1, shape2));
}

// edge1 along +X, edge2 at 45° in the XY plane -> expected angle = pi/4
void TestMeasure::BRepAngle_QuasiLinearBSpline45degrees_test()
{
    const TopoDS_Edge edge1 = makeQuasiLinearBSplineEdge(gp::Origin(), gp_Pnt(10., 0., 0.));
    const TopoDS_Edge edge2 = makeQuasiLinearBSplineEdge(gp::Origin(), gp_Pnt(10., 10., 0.));
    const MeasureAngle angle = MeasureToolBRep::brepAngle(edge1, edge2);
    QCOMPARE(static_cast<double>(UnitSystem::radians(angle.value)), MathConst::pi / 4.);
}

void TestMeasure::BRepLength_PolygonEdge_test()
{
    NCollection_Array1<gp_Pnt> points(1, 5);
    points.ChangeValue(1) = gp::Origin();
    points.ChangeValue(2) = gp_Pnt{0, 10, 0};
    points.ChangeValue(3) = gp_Pnt{0, 10, 5};
    points.ChangeValue(4) = gp_Pnt{7, 10, 5};
    points.ChangeValue(5) = gp_Pnt{7, 12, 5};
    const TopoDS_Edge edge = makePolygonEdge(points);
    const MeasureLength len = MeasureToolBRep::brepLength(edge);
    QCOMPARE(UnitSystem::millimeters(len.value).value, 24.);
}

void TestMeasure::BRepArea_TriangulationFace_test()
{
    auto progress = &TaskProgress::null();
    IO::OccStlReader reader;
    const bool okRead = reader.readFile("tests/inputs/face_trsf_scale_almost_1.stl", progress);
    QVERIFY(okRead);

    auto app = makeOccHandle<Application>();
    auto doc = app->newDocument();
    const NCollection_Sequence<TDF_Label> seqLabel = reader.transfer(doc, progress);
    QCOMPARE(seqLabel.Size(), 1);
    const TopoDS_Shape shape = doc->xcaf().shape(seqLabel.First());
    const MeasureArea area = MeasureToolBRep::brepArea(shape);
    QVERIFY(std::abs(double(UnitSystem::squareMillimeters(area.value)) - 597.6224) < 0.0001);
}

void TestMeasure::BRepBoundingBox_Sphere_test()
{
    const double sphereRadius = 50.;
    const TopoDS_Shape sphereShape = BRepPrimAPI_MakeSphere(sphereRadius);
    const MeasureBoundingBox bndBox = MeasureToolBRep::brepBoundingBox(sphereShape);
    QVERIFY(GeomUtils::equal(bndBox.cornerMin, gp_Pnt{-sphereRadius, -sphereRadius, -sphereRadius}));
    QVERIFY(GeomUtils::equal(bndBox.cornerMax, gp_Pnt{sphereRadius, sphereRadius, sphereRadius}));
    QCOMPARE(double(UnitSystem::millimeters(bndBox.xLength)), 2 * sphereRadius);
    QCOMPARE(double(UnitSystem::millimeters(bndBox.yLength)), 2 * sphereRadius);
    QCOMPARE(double(UnitSystem::millimeters(bndBox.zLength)), 2 * sphereRadius);
    QCOMPARE(double(UnitSystem::cubicMillimeters(bndBox.volume)), 8 * sphereRadius * sphereRadius * sphereRadius);
}

void TestMeasure::BRepBoundingBox_NullShape_test()
{
    const TopoDS_Shape nullShape;
    MAYO_QVERIFY_THROWS_EXCEPTION(IMeasureError, MeasureToolBRep::brepBoundingBox(nullShape));
}

void TestMeasure::DistanceDisplay_AxisComponents_test()
{
    MeasureDisplayConfig config;
    const gp_Pnt origin{ 0, 0, 0 };

    MeasureDistance planar;
    planar.type = MeasureDistance::Type::CenterToCenter;
    planar.pnt1 = origin;
    planar.pnt2 = gp_Pnt{ 3, 4, 0 };
    planar.value = 5 * Quantity_Millimeter;
    MeasureDisplayDistance displayPlanar(planar);
    displayPlanar.update(config);
    const QString textPlanar = QString::fromStdString(displayPlanar.text());
    QVERIFY(textPlanar.contains("Distance: 5mm"));
    QVERIFY(textPlanar.contains("#FF5500\">X</font>: 3mm"));
    QVERIFY(textPlanar.contains("#55FF00\">Y</font>: 4mm"));
    QVERIFY(!textPlanar.contains("#0077FF\">Z</font>:"));
    QCOMPARE(displayPlanar.graphicsObjectsCount(), 8);

    MeasureDistance spatial;
    spatial.type = MeasureDistance::Type::CenterToCenter;
    spatial.pnt1 = origin;
    spatial.pnt2 = gp_Pnt{ 1, 2, 2 };
    spatial.value = 3 * Quantity_Millimeter;
    MeasureDisplayDistance displaySpatial(spatial);
    displaySpatial.update(config);
    const QString textSpatial = QString::fromStdString(displaySpatial.text());
    QVERIFY(textSpatial.contains("Distance: 3mm"));
    QVERIFY(textSpatial.contains("#FF5500\">X</font>: 1mm"));
    QVERIFY(textSpatial.contains("#55FF00\">Y</font>: 2mm"));
    QVERIFY(textSpatial.contains("#0077FF\">Z</font>: 2mm"));
    QCOMPARE(displaySpatial.graphicsObjectsCount(), 10);

    MeasureDistance alongX;
    alongX.type = MeasureDistance::Type::Mininmum;
    alongX.pnt1 = origin;
    alongX.pnt2 = gp_Pnt{ 5, 0, 0 };
    alongX.value = 5 * Quantity_Millimeter;
    MeasureDisplayDistance displayAlongX(alongX);
    displayAlongX.update(config);
    const QString textAlongX = QString::fromStdString(displayAlongX.text());
    QVERIFY(textAlongX.contains("Min Distance: 5mm"));
    QVERIFY(textAlongX.contains("#FF5500\">X</font>: 5mm"));
    QVERIFY(!textAlongX.contains("#55FF00\">Y</font>:"));
    QVERIFY(!textAlongX.contains("#0077FF\">Z</font>:"));
    QCOMPARE(displayAlongX.graphicsObjectsCount(), 4);
}

void TestMeasure::PathDisplay_SegmentAndFromStart_test()
{
    MeasureDisplayConfig config;
    const gp_Pnt origin{ 0, 0, 0 };

    MeasurePath firstPoint;
    firstPoint.points = { origin };
    MeasureDisplayPath displayFirstPoint(firstPoint);
    displayFirstPoint.update(config);
    QVERIFY(displayFirstPoint.text().empty());
    QCOMPARE(displayFirstPoint.graphicsObjectsCount(), 1);

    MeasurePath oneStep;
    oneStep.points = { origin, gp_Pnt{ 3, 4, 0 } };
    MeasureDisplayPath displayOneStep(oneStep);
    displayOneStep.update(config);
    const QString textOneStep = QString::fromStdString(displayOneStep.text());
    const int splitOne = textOneStep.indexOf("From start:");
    QVERIFY(splitOne > 0);
    const QString segmentOne = textOneStep.left(splitOne);
    const QString fromStartOne = textOneStep.mid(splitOne);
    QVERIFY(segmentOne.contains("Segment: 5mm"));
    QVERIFY(segmentOne.contains("#FF5500\">X</font>: 3mm"));
    QVERIFY(segmentOne.contains("#55FF00\">Y</font>: 4mm"));
    QVERIFY(!segmentOne.contains("#0077FF\">Z</font>:"));
    QVERIFY(fromStartOne.startsWith("From start: 5mm"));
    QVERIFY(fromStartOne.contains("#FF5500\">X</font>: 3mm"));
    QVERIFY(fromStartOne.contains("#55FF00\">Y</font>: 4mm"));
    QVERIFY(!fromStartOne.contains("#0077FF\">Z</font>:"));
    QCOMPARE(displayOneStep.graphicsObjectsCount(), 8);

    // (0,0,0) -> (3,0,0) -> (3,4,0). Straight line from the start is 5mm.
    // Path length is 3 + 4 = 7mm. From-start X/Y are the coordinate deltas.
    MeasurePath twoSteps;
    twoSteps.points = { origin, gp_Pnt{ 3, 0, 0 }, gp_Pnt{ 3, 4, 0 } };
    MeasureDisplayPath displayTwoSteps(twoSteps);
    displayTwoSteps.update(config);
    const QString textTwoSteps = QString::fromStdString(displayTwoSteps.text());
    const int splitTwo = textTwoSteps.indexOf("From start:");
    QVERIFY(splitTwo > 0);
    const QString segmentTwo = textTwoSteps.left(splitTwo);
    const QString fromStartTwo = textTwoSteps.mid(splitTwo);
    QVERIFY(segmentTwo.contains("Segment: 4mm"));
    QVERIFY(!segmentTwo.contains("#FF5500\">X</font>:"));
    QVERIFY(segmentTwo.contains("#55FF00\">Y</font>: 4mm"));
    QVERIFY(!segmentTwo.contains("#0077FF\">Z</font>:"));
    QVERIFY(fromStartTwo.startsWith("From start: 7mm"));
    QVERIFY(!fromStartTwo.contains("From start: 5mm"));
    QVERIFY(fromStartTwo.contains("#FF5500\">X</font>: 3mm"));
    QVERIFY(fromStartTwo.contains("#55FF00\">Y</font>: 4mm"));
    QVERIFY(!fromStartTwo.contains("#0077FF\">Z</font>:"));
    QCOMPARE(displayTwoSteps.graphicsObjectsCount(), 11);
}

} // namespace Mayo

QTEST_APPLESS_MAIN(Mayo::TestMeasure)
