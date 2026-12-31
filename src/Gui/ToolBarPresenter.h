// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <FCGlobal.h>
#include <Base/Parameter.h>

class QToolBar;

namespace Gui
{

/**
 * Presentation seam for managed toolbars in ToolBarManager.
 *
 * Separates physical QToolBar visibility and layout parameter persistence
 * from ToolBarManager's content, action-mirroring, and availability logic.
 */
class GuiExport ToolBarPresenter
{
public:
    enum class LayoutGroup
    {
        Toolbars,
        StatusBar,
        MenuBarLeft,
        MenuBarRight,
    };

    ToolBarPresenter() = default;
    virtual ~ToolBarPresenter() = default;

    ToolBarPresenter(const ToolBarPresenter&) = delete;
    ToolBarPresenter& operator=(const ToolBarPresenter&) = delete;
    ToolBarPresenter(ToolBarPresenter&&) = delete;
    ToolBarPresenter& operator=(ToolBarPresenter&&) = delete;

    virtual void setToolBarVisible(QToolBar* toolbar, bool visible) = 0;
    virtual bool isToolBarVisible(const QToolBar* toolbar) const = 0;
    virtual ParameterGrp::handle layoutGroup(LayoutGroup group) const = 0;

    static const char* layoutGroupName(LayoutGroup group);
};

/**
 * Classic toolbar presenter preserving FreeCAD's existing QToolBar visibility
 * and BaseApp/MainWindow/<group> parameter groups.
 */
class GuiExport ClassicToolBarPresenter: public ToolBarPresenter
{
public:
    void setToolBarVisible(QToolBar* toolbar, bool visible) override;
    bool isToolBarVisible(const QToolBar* toolbar) const override;
    ParameterGrp::handle layoutGroup(LayoutGroup group) const override;
};

}  // namespace Gui
