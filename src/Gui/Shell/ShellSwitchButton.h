// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <QAbstractButton>
#include <QSize>
#include <QString>

#include <FCGlobal.h>

class QEvent;
class QPaintEvent;

namespace Gui
{

/**
 * Compact chrome pill button placed in the top-right menu-bar corner in both
 * Classic and Modern UI shells to invoke Std_SwitchShell with one click.
 */
class GuiExport ShellSwitchButton: public QAbstractButton
{
    Q_OBJECT
    Q_PROPERTY(QString targetShellId READ targetShellId)

public:
    explicit ShellSwitchButton(QWidget* parent = nullptr);
    ~ShellSwitchButton() override = default;

    QString targetShellId() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public Q_SLOTS:
    void refreshState();

protected:
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent* event) override;
#else
    void enterEvent(QEvent* event) override;
#endif
    void leaveEvent(QEvent* event) override;

private:
    void notifyMenuBarGeometry();
};

}  // namespace Gui
