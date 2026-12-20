/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/signal.h"
#include "../base/libtree.h"
#include "../measure/measure_display.h"
#include "../measure/measure_tool.h"

#include <QtWidgets/QWidget>
#include <memory>
#include <vector>

namespace Mayo {

class GuiDocument;

// Widget panel dedicated to measurements in 3D view
class WidgetMeasure : public QWidget {
    Q_OBJECT
public:
    WidgetMeasure(GuiDocument* guiDoc, QWidget* parent = nullptr);
    ~WidgetMeasure();

    void setMeasureOn(bool on);

    static void addTool(std::unique_ptr<IMeasureTool> tool);

signals:
    void sizeAdjustmentRequested();

private:
    void onMeasureTypeChanged(int id);
    void eraseAllMeasureDisplays();
    void onMeasureUnitsChanged();

    static MeasureType toMeasureType(int comboBoxId);
    static LengthUnit toMeasureLengthUnit(int comboBoxId);
    static AngleUnit toMeasureAngleUnit(int comboBoxId);
    static AreaUnit toMeasureAreaUnit(int comboBoxId);
    static VolumeUnit toMeasureVolumeUnit(int comboBoxId);

    MeasureType currentMeasureType() const;
    MeasureDisplayConfig currentMeasureDisplayConfig() const;

    void onGraphicsSelectionChanged();
    void updatePathMeasure();
    void rebuildPathDisplay();
    void undoPathPoint();
    void redoPathPoint();
    void onDocumentEntityAdded(TreeNodeId entityNodeId);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

    void updateMessagePanel();

    using IMeasureDisplayPtr = std::unique_ptr<IMeasureDisplay>;
    void eraseMeasureDisplay(const IMeasureDisplay* measure);

    // Provides link between GraphicsOwner and IMeasureDisplay object
    struct GraphicsOwner_MeasureDisplay {
        GraphicsOwnerPtr gfxOwner;
        const IMeasureDisplay* measureDisplay = nullptr;
    };
    void addLink(const GraphicsOwnerPtr& owner, const IMeasureDisplayPtr& measure);
    void eraseLink(const GraphicsOwner_MeasureDisplay* link);
    const GraphicsOwner_MeasureDisplay* findLink(const GraphicsOwnerPtr& owner) const;

    // -- Attributes
    class Ui_WidgetMeasure* m_ui = nullptr;
    GuiDocument* m_guiDoc = nullptr;
    std::vector<GraphicsOwnerPtr> m_vecSelectedOwner;
    // Points of the path measure, in click order. A point is the 3D pick on the shape,
    // so several points can lie on the same face or edge.
    std::vector<gp_Pnt> m_pathPoints;
    // Points removed by undo, in the order they can be restored.
    std::vector<gp_Pnt> m_pathRedo;
    std::vector<IMeasureDisplayPtr> m_vecMeasureDisplay;
    std::vector<GraphicsOwner_MeasureDisplay> m_vecLinkGfxOwnerMeasure;
    IMeasureTool* m_tool = nullptr;
    QString m_errorMessage;
    SignalConnectionHandle m_connGraphicsSelectionChanged;
    SignalConnectionHandle m_connDocumentEntityAdded;
};

} // namespace Mayo
