/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "test_base.h"

#include "../src/base/quantity.h"
#include "../src/base/unit.h"
#include "../src/base/unit_system.h"

#include <cmath>
#include <cstring>
#include <tuple>

Q_DECLARE_METATYPE(Mayo::UnitSystem::TranslateResult)

namespace Mayo {

namespace {

using TestData = std::tuple<const char*, UnitSystem::TranslateResult, UnitSystem::TranslateResult>;

} // namespace

// For the sake of QCOMPARE()
bool operator==(const UnitSystem::TranslateResult& lhs, const UnitSystem::TranslateResult& rhs)
{
    return std::abs(lhs.value - rhs.value) < 1e-6
           && std::strcmp(lhs.strUnit, rhs.strUnit) == 0
           && std::abs(lhs.factor - rhs.factor) < 1e-6
        ;
}

void TestBase::UnitSystem_test()
{
    constexpr double radDeg = Quantity_Degree.value();
    const auto trActual = UnitSystem::degrees(3.14159265358979323846 * Quantity_Radian);
    const auto trExpected = UnitSystem::TranslateResult{180., "°", radDeg};
    QCOMPARE(trActual, trExpected);
}

void TestBase::UnitSystem_translate_test()
{
    QFETCH(UnitSystem::TranslateResult, trResultActual);
    QFETCH(UnitSystem::TranslateResult, trResultExpected);
    QCOMPARE(trResultActual, trResultExpected);
}

void TestBase::UnitSystem_translate_test_data()
{
    QTest::addColumn<UnitSystem::TranslateResult>("trResultActual");
    QTest::addColumn<UnitSystem::TranslateResult>("trResultExpected");

    const UnitSystem::Schema schemaSI = UnitSystem::SI;
    const TestData allTestData[] = {
        { "80mm", UnitSystem::translate(schemaSI, 80 * Quantity_Millimeter), {80., "mm", 1.} },
        { "8cm", UnitSystem::translate(schemaSI, 8 * Quantity_Centimeter), {80., "mm", 1.} },
        { "8m", UnitSystem::translate(schemaSI, 8 * Quantity_Meter), {8000., "mm", 1.} },
        { "50mm²", UnitSystem::translate(schemaSI, 0.5 * Quantity_SquareCentimeter), {50., "mm²", 1.} },
        { "25kg/m³", UnitSystem::translate(schemaSI, 25 * Quantity_KilogramPerCubicMeter), {25., "kg/m³", 1.} },
        { "40kg/m³", UnitSystem::translate(schemaSI, 0.04 * Quantity_GramPerCubicCentimeter), {40., "kg/m³", 1.} },
    };
    for (const auto& td : allTestData)
        QTest::newRow(std::get<0>(td)) << std::get<1>(td) << std::get<2>(td);
}

void TestBase::UnitSystem_translateLength_test()
{
    QFETCH(UnitSystem::TranslateResult, trResultActual);
    QFETCH(UnitSystem::TranslateResult, trResultExpected);
    QCOMPARE(trResultActual, trResultExpected);
}

void TestBase::UnitSystem_translateLength_test_data()
{
    QTest::addColumn<UnitSystem::TranslateResult>("trResultActual");
    QTest::addColumn<UnitSystem::TranslateResult>("trResultExpected");

    using LU = LengthUnit;
    auto trLen = [](QuantityLength len, LU unit) { return UnitSystem::translateLength(len, unit); };
    const TestData allTestData[] = {
        { "nm", trLen(Quantity_Nanometer, LU::Nanometer),  {1., "nm", 1e-6} },
        { "µm", trLen(Quantity_Micrometer, LU::Micrometer), {1., "µm", 1e-3} },
        { "mm", trLen(Quantity_Millimeter, LU::Millimeter), {1., "mm", 1.} },
        { "cm", trLen(Quantity_Centimeter, LU::Centimeter), {1., "cm", 10.} },
        { "dm", trLen(Quantity_Decimeter, LU::Decimeter),  {1., "dm", 100.} },
        { "m",  trLen(Quantity_Meter, LU::Meter), {1., "m",  1000.} },
        { "km", trLen(Quantity_Kilometer, LU::Kilometer), {1., "km", 1e6} },
        { "nmi", trLen(Quantity_NauticalMile, LU::NauticalMile), {1., "nmi", 1852 * 1e6} },
        { "thou", trLen(Quantity_Thou, LU::Thou), {1., "thou", 0.0254} },
        { "inch", trLen(Quantity_Inch, LU::Inch), {1., "in",   25.4} },
        { "link", trLen(Quantity_Link, LU::Link), {1., "link", 201.168} },
        { "foot", trLen(Quantity_Foot, LU::Foot), {1., "ft",   304.8} },
        { "yard", trLen(Quantity_Yard, LU::Yard), {1., "yd",   914.4} },
        { "rod",  trLen(Quantity_Rod, LU::Rod), {1., "rod",  5029.2} },
        { "chain", trLen(Quantity_Chain, LU::Chain), {1., "chain", 20116.8} },
        { "fur",  trLen(Quantity_Furlong, LU::Furlong), {1., "fur", 201168} },
        { "mile", trLen(Quantity_Mile, LU::Mile), {1., "mi",  1609344} },
        { "league", trLen(Quantity_League, LU::League), {1., "league", 4828032} }
    };
    for (const auto& td : allTestData)
        QTest::newRow(std::get<0>(td)) << std::get<1>(td) << std::get<2>(td);
}

void TestBase::UnitSystem_translateArea_test()
{
    QFETCH(UnitSystem::TranslateResult, trResultActual);
    QFETCH(UnitSystem::TranslateResult, trResultExpected);
    QCOMPARE(trResultActual, trResultExpected);
}

void TestBase::UnitSystem_translateArea_test_data()
{
    QTest::addColumn<UnitSystem::TranslateResult>("trResultActual");
    QTest::addColumn<UnitSystem::TranslateResult>("trResultExpected");

    using AU = AreaUnit;
    auto trArea = [](QuantityArea ar, AU unit) { return UnitSystem::translateArea(ar, unit); };
    const TestData allTestData[] = {
        { "sqr-mm", trArea(Quantity_SquareMillimeter, AU::SquareMillimeter), {1., "mm²", 1.} },
        { "sqr-cm", trArea(Quantity_SquareCentimeter, AU::SquareCentimeter), {1., "cm²", 100.} },
        { "sqr-m", trArea(Quantity_SquareMeter, AU::SquareMeter), {1., "m²", 1e6} },
        { "sqr-km", trArea(Quantity_SquareKilometer, AU::SquareKilometer), {1., "km²", 1e12} },
        { "sqr-inch", trArea(Quantity_SquareInch, AU::SquareInch), {1., "in²", 645.16} },
        { "sqr-foot", trArea(Quantity_SquareFoot, AU::SquareFoot), {1., "ft²", 92903.04} },
        { "sqr-yard", trArea(Quantity_SquareYard, AU::SquareYard), {1., "yd²", 836127.36} },
        { "sqr-mile", trArea(Quantity_SquareMile, AU::SquareMile), {1., "mi²", 1609344. * 1609344.} }
    };
    for (const auto& td : allTestData)
        QTest::newRow(std::get<0>(td)) << std::get<1>(td) << std::get<2>(td);
}

void TestBase::UnitSystem_translateVolume_test()
{
    QFETCH(UnitSystem::TranslateResult, trResultActual);
    QFETCH(UnitSystem::TranslateResult, trResultExpected);
    QCOMPARE(trResultActual, trResultExpected);
}

void TestBase::UnitSystem_translateVolume_test_data()
{
    QTest::addColumn<UnitSystem::TranslateResult>("trResultActual");
    QTest::addColumn<UnitSystem::TranslateResult>("trResultExpected");

    using VU = VolumeUnit;
    auto trVol = [](QuantityVolume vol, VU unit) { return UnitSystem::translateVolume(vol, unit); };
    const TestData allTestData[] = {
        { "cubic-mm", trVol(Quantity_CubicMillimeter, VU::CubicMillimeter), {1., "mm³", 1.} },
        { "cubic-cm", trVol(Quantity_CubicCentimeter, VU::CubicCentimeter), {1., "cm³", 1000.} },
        { "cubic-m", trVol(Quantity_CubicMeter, VU::CubicMeter), {1., "m³", 1e9} },
        { "cubic-in", trVol(Quantity_CubicInch, VU::CubicInch), {1., "in³", 16387.064} },
        { "cubic-ft", trVol(Quantity_CubicFoot, VU::CubicFoot), {1., "ft³", 304.8 * 92903.04} },
        { "liter", trVol(Quantity_Liter, VU::Liter), {1., "L", 1e6} },
        { "imperial gallon", trVol(Quantity_ImperialGallon, VU::ImperialGallon), {1., "GBgal", 1e6 * 4.54609} },
        { "US gallon", trVol(Quantity_USGallon, VU::USGallon), {1., "USgal", 1e6 * 3.785411784} }
    };
    for (const auto& td : allTestData)
        QTest::newRow(std::get<0>(td)) << std::get<1>(td) << std::get<2>(td);
}

void TestBase::UnitSystem_milliseconds_test()
{
    QFETCH(UnitSystem::TranslateResult, trResultActual);
    QFETCH(UnitSystem::TranslateResult, trResultExpected);
    QCOMPARE(trResultActual, trResultExpected);
}

void TestBase::UnitSystem_milliseconds_test_data()
{
    QTest::addColumn<UnitSystem::TranslateResult>("trResultActual");
    QTest::addColumn<UnitSystem::TranslateResult>("trResultExpected");

    auto msecs = [](QuantityTime t) { return UnitSystem::milliseconds(t); };
    auto qtyMsecs = Quantity_Millisecond.value();
    const TestData allTestData[] = {
        { "time(1s)", msecs(1 * Quantity_Second), { 1000., "ms", qtyMsecs } },
        { "time(5s)", msecs(5 * Quantity_Second), { 5000., "ms", qtyMsecs } },
        { "time(2min)", msecs(2 * Quantity_Minute), { 2 * 60 * 1000., "ms", qtyMsecs } }
    };
    for (const auto& td : allTestData)
        QTest::newRow(std::get<0>(td)) << std::get<1>(td) << std::get<2>(td);
}

} // namespace Mayo
