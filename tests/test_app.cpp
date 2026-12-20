/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

// Avoid MSVC conflicts with M_E, M_LOG2, ...
#if defined(_MSC_VER) && !defined(_USE_MATH_DEFINES)
#  define _USE_MATH_DEFINES
#endif

#include "test_app.h"

#include "../src/app/app_ui_state.h"
#include "../src/app/brep_meshing.h"
#include "../src/app/document_files_watcher.h"
#include "../src/app/qstring_utils.h"
#include "../src/app/qtgui_utils.h"
#include "../src/app/recent_files.h"
#include "../src/base/application.h"
#include "../src/base/brep_utils.h"
#include "../src/base/document.h"
#include "../src/base/tkernel_utils.h"
#include "../src/qtcommon/filepath_conv.h"
#include "../src/qtcommon/qstring_conv.h"
#include "../src/qtcommon/qtcore_utils.h"

#include <BRepPrimAPI_MakeSphere.hxx>

#include <QtCore/QtDebug>
#include <QtCore/QDataStream>
#include <QtCore/QFile>
#include <QtCore/QTemporaryFile>
#include <QtCore/QVariant>
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>
#include <QtTest/QSignalSpy>

Q_DECLARE_METATYPE(Quantity_NameOfColor)

namespace Mayo {

namespace {

QPixmap createColorPixmap(const QColor& color, const QSize& size = {64, 64})
{
    QPixmap pix(size);
    QPainter painter(&pix);
    painter.fillRect(0, 0, size.width(), size.height(), color);
    return pix;
}

FilePath temporaryFilePath()
{
    QTemporaryFile file;
    return file.open() ? filepathFrom(QFileInfo(file)) : FilePath{};
}

RecentFile createRecentFile(const QPixmap& thumbnail)
{
    RecentFile rf;
    QTemporaryFile file;
    if (file.open()) {
        rf.filepath = filepathFrom(QFileInfo(file));
        rf.thumbnailTimestamp = RecentFile::timestampLastModified(rf.filepath);
    }

    rf.thumbnail.imageData = QtGuiUtils::toQByteArray(thumbnail);
    rf.thumbnail.imageCacheKey = thumbnail.cacheKey();
    return rf;
}

int meshTriangleCount(const TopoDS_Shape& shape)
{
    int count = 0;
    BRepUtils::forEachSubFace(shape, [&](const TopoDS_Face& face) {
        TopLoc_Location loc;
        auto tri = BRep_Tool::Triangulation(face, loc);
        count += tri ? tri->NbTriangles() : 0;
    });
    return count;
}

} // namespace

void TestApp::BRepMeshingUtils_compute_allQualityLevels_test()
{
    const BRepMeshingOptions::Quality qualities[] = {
        BRepMeshingOptions::Quality::VeryCoarse,
        BRepMeshingOptions::Quality::Coarse,
        BRepMeshingOptions::Quality::Normal,
        BRepMeshingOptions::Quality::Precise,
        BRepMeshingOptions::Quality::VeryPrecise
    };

    int previousTriangleCount = 0;

    for (auto quality : qualities) {
        const TopoDS_Shape shape = BRepPrimAPI_MakeSphere(20.);
        BRepMeshingUtils::compute(shape, {quality});

        const int triangles = meshTriangleCount(shape);
        QVERIFY(triangles > 0);
        // Expected behavior: finer quality should not reduce mesh density
        QVERIFY(triangles >= previousTriangleCount);

        previousTriangleCount = triangles;
    }
}

void TestApp::BRepMeshingUtils_compute_userDefined_test()
{
    const TopoDS_Shape shape = BRepPrimAPI_MakeSphere(20);
    BRepMeshingOptions options;
    options.quality = BRepMeshingOptions::Quality::UserDefined;
    options.customChordalDeflection = 0.2 * Quantity_Millimeter;
    options.customAngularDeflection = 10 * Quantity_Degree;
    BRepMeshingUtils::compute(shape, options);
    qDebug() << "triCount=" << meshTriangleCount(shape);
    QVERIFY(meshTriangleCount(shape) > 0);
}

void TestApp::DocumentFilesWatcher_test()
{
    auto app = makeOccHandle<Application>();

    DocumentFilesWatcher docFilesWatcher(app);
    const int signalSendDelay_ms = 250;
    docFilesWatcher.setSignalSendDelay(signalSendDelay_ms * Quantity_Millisecond);
    docFilesWatcher.enable(true);
    Document::Identifier changedDocId = -1;
    int signalCallCount = 0;
    docFilesWatcher.signalDocumentFileChanged.connectSlot([&](DocumentPtr changedDoc) {
        changedDocId = changedDoc->identifier();
        ++signalCallCount;
    });

    const FilePath cadFilePath = "tests/outputs/temp-cube.ply";
    auto fnCopyCadFile = [=]{
        std_filesystem::copy_file(
            "tests/inputs/cube.ply",
            cadFilePath,
            std_filesystem::copy_options::overwrite_existing
        );
    };

    fnCopyCadFile();
    DocumentPtr doc = app->newDocument();
    doc->setFilePath(cadFilePath);

    // Check file change on document is caught
    bool okWait = false;
    this->runWithinEventLoop([&]{
        fnCopyCadFile();
        okWait = QTest::qWaitFor([&]{ return changedDocId != -1; });
    });
    QVERIFY(okWait);
    QCOMPARE(signalCallCount, 1);
    QCOMPARE(changedDocId, doc->identifier());

    // Check further file changes are not monitored until last one is acknowledged
    changedDocId = -1;
    signalCallCount = 0;
    this->runWithinEventLoop([&]{
        fnCopyCadFile();
        QTest::qWait(signalSendDelay_ms * 1.5);
    });
    QCOMPARE(changedDocId, -1);
    QCOMPARE(signalCallCount, 0);

    // Check closing document unmonitors file in DocumentFilesWatcher
    docFilesWatcher.acknowledgeDocumentFileChange(doc);
    app->closeDocument(doc);
    changedDocId = -1;
    this->runWithinEventLoop([&]{
        fnCopyCadFile();
        QTest::qWait(signalSendDelay_ms * 1.5);
     });
    QCOMPARE(changedDocId, -1);
    QCOMPARE(signalCallCount, 0);
}

void TestApp::FilePathConv_test()
{
    const char strTestPath[] = "../as1-oc-214 - 測試文件.stp";

    {
        const QByteArray testPathQt = strTestPath;
        const FilePath testPath = filepathFrom(testPathQt);
        QCOMPARE(filepathTo<QByteArray>(testPath), testPathQt);
    }

    {
        const QString testPathQt = strTestPath;
        const FilePath testPath = filepathFrom(testPathQt);
        QCOMPARE(filepathTo<QString>(testPath), testPathQt);
    }
}

void TestApp::QStringUtils_append_test()
{
    QFETCH(QString, strExpected);
    QFETCH(QString, str1);
    QFETCH(QString, str2);
    QFETCH(QLocale, locale);

    QString strActual = str1;
    QStringUtils::append(&strActual, str2, locale);
    QCOMPARE(strActual, strExpected);
}

void TestApp::QStringUtils_append_test_data()
{
    QTest::addColumn<QString>("strExpected");
    QTest::addColumn<QString>("str1");
    QTest::addColumn<QString>("str2");
    QTest::addColumn<QLocale>("locale");

    QTest::newRow("locale_c")
            << QString("1234")
            << QStringLiteral("12")
            << QStringLiteral("34")
            << QLocale::c();
    QTest::newRow("locale_fr")
            << QString("1234")
            << QStringLiteral("12")
            << QStringLiteral("34")
            << QLocale(QLocale::French);
    QTest::newRow("locale_arabic")
            << QString("3412")
            << QStringLiteral("12")
            << QStringLiteral("34")
            << QLocale(QLocale::Arabic);
    QTest::newRow("locale_syriac")
            << QString("3412")
            << QStringLiteral("12")
            << QStringLiteral("34")
            << QLocale(QLocale::Syriac);
}

void TestApp::QStringUtils_text_test()
{
    QFETCH(QString, strActual);
    QFETCH(QString, strExpected);
    QCOMPARE(strActual, strExpected);
}

void TestApp::QStringUtils_text_test_data()
{
    QTest::addColumn<QString>("strActual");
    QTest::addColumn<QString>("strExpected");

    const QStringUtils::TextOptions opts_c_si_2 = { QLocale::c(), UnitSystem::SI, 2 };
    const QStringUtils::TextOptions opts_fr_si_2 = {
        QLocale(QLocale::French, QLocale::France), UnitSystem::SI, 2
    };
    QTest::newRow("c_0.1")
            << QStringUtils::text(0.1, opts_c_si_2)
            << QStringLiteral("0.1");
    QTest::newRow("c_0.155")
            << QStringUtils::text(0.155, opts_c_si_2)
            << QStringLiteral("0.15");
    QTest::newRow("c_0.159")
            << QStringUtils::text(0.159, opts_c_si_2)
            << QStringLiteral("0.16");
    QTest::newRow("fr_1.4995")
            << QStringUtils::text(1.4995, opts_fr_si_2)
            << QStringLiteral("1,5");
    QTest::newRow("c_pnt0.55,4.8977,15.1445")
            << QStringUtils::text(gp_Pnt(0.55, 4.8977, 15.1445), opts_c_si_2)
            << QStringLiteral("(0.55 4.9 15.14) mm");
}

void TestApp::RecentFiles_test()
{
    RecentFiles recentFiles;
    recentFiles.push_back(createRecentFile(createColorPixmap(Qt::blue)));
    recentFiles.push_back(createRecentFile(createColorPixmap(Qt::white)));
    recentFiles.push_back(createRecentFile(createColorPixmap(Qt::red)));

    RecentFiles recentFiles_read;
    {
        QByteArray data;
        QDataStream wstream(&data, QIODevice::WriteOnly);
        RecentFileIO::write(wstream, recentFiles);
        QDataStream rstream(&data, QIODevice::ReadOnly);
        RecentFileIO::read(rstream, &recentFiles_read);
    }

    QCOMPARE(recentFiles.size(), recentFiles_read.size());
    for (RecentFiles::size_type i = 0; i < recentFiles.size(); ++i) {
        const RecentFile& lhs = recentFiles.at(i);
        const RecentFile& rhs = recentFiles_read.at(i);
        QCOMPARE(lhs.filepath, rhs.filepath);
        QVERIFY(lhs.thumbnailTimestamp != -1);
        QCOMPARE(lhs.thumbnailTimestamp, rhs.thumbnailTimestamp);
        QCOMPARE(lhs.thumbnail.imageData.size(), rhs.thumbnail.imageData.size());
        const QPixmap lhsPix = QtGuiUtils::toQPixmap(lhs.thumbnail.imageData);
        const QPixmap rhsPix = QtGuiUtils::toQPixmap(rhs.thumbnail.imageData);
        const QImage lhsImg = lhsPix.toImage();
        const QImage rhsImg = rhsPix.toImage();
        for (int x = 0; x < lhsPix.width(); ++x) {
            for (int y = 0; y < lhsPix.height(); ++y) {
                QCOMPARE(lhsImg.pixel(x, y), rhsImg.pixel(x, y));
            }
        } // endfor
    }
}

void TestApp::RecentFiles_QPixmap_test()
{
    QByteArray bytes;
    {
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream << uint32_t(1);
        stream << filepathTo<QString>(temporaryFilePath());
        stream << QPixmap();//createColorPixmap(Qt::blue);
        stream << qint64(1);
    }

    {
        RecentFiles recentFiles;
        QDataStream stream(bytes);
        // Should not crash
        RecentFileIO::read(stream, &recentFiles);
    }
}

void TestApp::AppUiState_test()
{
    AppUiState uiState;
    // NOTE
    // This is the result of:
    //     QWidget widget;
    //     auto data = widget.saveGeometry();
    const uint8_t widgetSaveGeometry_data[] = {
        0x01, 0xD9, 0xD0, 0xCB, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x02, 0x7F, 0x00, 0x00, 0x01, 0xDF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x02, 0x7F, 0x00, 0x00, 0x01, 0xDF, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x07, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x02, 0x7F, 0x00, 0x00, 0x01, 0xDF
    };
    uiState.set("mainWindowGeometry", AppUiState::Variant{widgetSaveGeometry_data});
    uiState.set("pageDocuments_isLeftSideBarVisible", true);
    const std::vector<uint8_t> blobSave = AppUiState::toBlob(uiState);

    bool ok = false;
    const auto uiState_read = AppUiState::fromBlob(blobSave, &ok);
    QVERIFY(ok);
    QCOMPARE(
        uiState.get("mainWindowGeometry"),
        uiState_read.get("mainWindowGeometry")
    );
    QCOMPARE(
        uiState.get("pageDocuments_isLeftSideBarVisible"),
        uiState_read.get("pageDocuments_isLeftSideBarVisible")
    );
 }

void TestApp::StringConv_test()
{
    const QString text = "test_éç²µ§_测试_Тест";
    QCOMPARE(to_QString(string_conv<TCollection_AsciiString>(text)), text);
    QCOMPARE(to_QString(to_OccHandleHAsciiString(text)), text);
    QCOMPARE(to_QString(to_stdString(text)), text);
    QCOMPARE(to_QString(to_OccExtString(text)), text);
}

void TestApp::QtGuiUtils_test()
{
    const QColor qtColor(51, 75, 128);
    const QColor qtColorA(51, 75, 128, 87);
    auto occColor = QtGuiUtils::toOccColor(qtColor, TKernelUtils::preferredRgbColorType());
    auto occColorA = QtGuiUtils::toOccColorRGBA(qtColorA, TKernelUtils::preferredRgbColorType());
    QCOMPARE(QtGuiUtils::toQColor(occColor), qtColor);
    QCOMPARE(QtGuiUtils::toQColor(occColorA), qtColorA);
}

void TestApp::QtGuiUtils_toOccPixmap_test()
{
    QImage qtImage(2, 2, QImage::Format_RGBA8888);
    qtImage.setPixelColor(0, 0, QColor(255, 0, 0, 255));
    qtImage.setPixelColor(1, 0, QColor(0, 255, 0, 128));
    qtImage.setPixelColor(0, 1, QColor(0, 0, 255, 64));
    qtImage.setPixelColor(1, 1, QColor(12, 34, 56, 78));

    Image_PixMap occPixmap;
    QVERIFY(QtGuiUtils::toOccPixmap(qtImage, occPixmap));

    QCOMPARE(occPixmap.Format(), Image_Format_RGBA);
    QCOMPARE(occPixmap.Width(), size_t(2));
    QCOMPARE(occPixmap.Height(), size_t(2));

    QVERIFY(occPixmap.PixelColor(0, 0).IsEqual(
        QtGuiUtils::toOccColorRGBA(qtImage.pixelColor(0, 0), Quantity_TOC_RGB)
    ));
    QVERIFY(occPixmap.PixelColor(1, 0).IsEqual(
        QtGuiUtils::toOccColorRGBA(qtImage.pixelColor(1, 0), Quantity_TOC_RGB)
    ));
    QVERIFY(occPixmap.PixelColor(0, 1).IsEqual(
        QtGuiUtils::toOccColorRGBA(qtImage.pixelColor(0, 1), Quantity_TOC_RGB)
    ));
    QVERIFY(occPixmap.PixelColor(1, 1).IsEqual(
        QtGuiUtils::toOccColorRGBA(qtImage.pixelColor(1, 1), Quantity_TOC_RGB)
    ));
}

void TestApp::QtGuiUtils_toOccPixmap_nullPixmap_test()
{
    const QImage qtImage;
    Image_PixMap occPixmap;
    QVERIFY(!QtGuiUtils::toOccPixmap(qtImage, occPixmap));
}

void TestApp::QtGuiUtils_toOccPixmap_copy_test()
{
    QImage qtImage(1, 1, QImage::Format_RGBA8888);
    qtImage.setPixelColor(0, 0, QColor(255, 0, 0, 255));

    Image_PixMap occPixmap;
    QVERIFY(QtGuiUtils::toOccPixmap(qtImage, occPixmap));

    // Modify the source after conversion
    qtImage.setPixelColor(0, 0, QColor(0, 255, 0, 255));

    const Quantity_ColorRGBA color = occPixmap.PixelColor(0, 0);
    QCOMPARE(color.GetRGB().Red(), 1.f);
    QCOMPARE(color.GetRGB().Green(), 0.f);
    QCOMPARE(color.GetRGB().Blue(), 0.f);
}

void TestApp::QtGuiUtils_toColor_test()
{
    QFETCH(QColor, input);
    QFETCH(double, expectedR);
    QFETCH(double, expectedG);
    QFETCH(double, expectedB);
    QFETCH(double, expectedAlpha);

    const auto colorType = TKernelUtils::preferredRgbColorType();
    const Quantity_Color expectedRgb(expectedR, expectedG, expectedB, colorType);

    // Quantity_Color
    const auto occColor = QtGuiUtils::toOccColor(input, colorType);
    QVERIFY(occColor.IsEqual(expectedRgb));

    // Quantity_ColorRGBA
    const Quantity_ColorRGBA occColorRgba = QtGuiUtils::toOccColorRGBA(input, colorType);
    QVERIFY(occColorRgba.GetRGB().IsEqual(expectedRgb));
    QCOMPARE(occColorRgba.Alpha(), static_cast<float>(expectedAlpha));
}

void TestApp::QtGuiUtils_toColor_test_data()
{
    QTest::addColumn<QColor>("input");
    QTest::addColumn<double>("expectedR");
    QTest::addColumn<double>("expectedG");
    QTest::addColumn<double>("expectedB");
    QTest::addColumn<double>("expectedAlpha");

    QTest::newRow("red")         << QColor(255, 0, 0, 255)   << 1.0  << 0.0  << 0.0  << 1.0;
    QTest::newRow("green")       << QColor(0, 255, 0, 255)   << 0.0  << 1.0  << 0.0  << 1.0;
    QTest::newRow("blue")        << QColor(0, 0, 255, 255)   << 0.0  << 0.0  << 1.0  << 1.0;
    QTest::newRow("black")       << QColor(0, 0, 0, 255)     << 0.0  << 0.0  << 0.0  << 1.0;
    QTest::newRow("white")       << QColor(255, 255, 255, 255) << 1.0 << 1.0 << 1.0 << 1.0;
    QTest::newRow("transparent") << QColor(0, 255, 0, 0)     << 0.0  << 1.0  << 0.0  << 0.0;
    QTest::newRow("half-alpha")  << QColor(0, 0, 255, 128)   << 0.0  << 0.0  << 1.0  << (128 / 255.0);
    QTest::newRow("arbitrary")   << QColor(12, 34, 56, 78)   << (12 / 255.0) << (34 / 255.0) << (56 / 255.0) << (78 / 255.0);
}

void TestApp::QtGuiUtils_toColor_NameOfColor_test()
{
    QFETCH(QColor, input);
    QFETCH(Quantity_NameOfColor, expectedName);

    const auto occColorName = QtGuiUtils::toOccColorName(input, Quantity_TOC_RGB);
    QCOMPARE(occColorName, expectedName);
}

void TestApp::QtGuiUtils_toColor_NameOfColor_test_data()
{
    QTest::addColumn<QColor>("input");
    QTest::addColumn<Quantity_NameOfColor>("expectedName");

    QTest::newRow("red")   << QColor(255, 0, 0)   << Quantity_NOC_RED;
    QTest::newRow("black") << QColor(0, 0, 0)     << Quantity_NOC_BLACK;
    QTest::newRow("white") << QColor(255, 255, 255) << Quantity_NOC_WHITE;
}

void TestApp::initTestCase()
{
    int argc = 0;
    m_app = new QGuiApplication(argc, nullptr);
}

void TestApp::cleanupTestCase()
{
    delete m_app;
    m_app = nullptr;
}

void TestApp::runWithinEventLoop(const std::function<void()>& fn, int delayMSec)
{
    QTimer::singleShot(delayMSec, m_app, [&]{
        fn();
        m_app->exit();
    });
    m_app->exec();
}

} // namespace Mayo

QTEST_APPLESS_MAIN(Mayo::TestApp)
