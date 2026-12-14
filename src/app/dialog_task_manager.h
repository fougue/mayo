/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/task_common.h"

#include <QtCore/QElapsedTimer>
#include <QtWidgets/QDialog>
#include <unordered_map>

class QTimer;

namespace Mayo {

class TaskManager;

class DialogTaskManager : public QDialog {
    Q_OBJECT
public:
    DialogTaskManager(TaskManager* taskMgr, QWidget* parent = nullptr);
    ~DialogTaskManager();

private:
    class TaskWidget;
    TaskWidget* taskWidget(TaskId taskId);

    void onTaskStarted(TaskId taskId);
    void onTaskEnded(TaskId taskId);
    void onTaskProgress(TaskId taskId, double percent);
    void onTaskProgressStep(TaskId taskId, std::string_view name);
    void interruptTask();

    class Ui_DialogTaskManager* m_ui = nullptr;
    TaskManager* m_taskMgr = nullptr;
    std::unordered_map<TaskId, TaskWidget*> m_taskIdToWidget;
    unsigned m_taskCount = 0;
    QTimer* m_showTimer = nullptr;
    QTimer* m_hideTimer = nullptr;
    QElapsedTimer m_shownElapsed;
};

} // namespace Mayo
