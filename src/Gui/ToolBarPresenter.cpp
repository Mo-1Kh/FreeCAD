// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <string>

#include <QToolBar>

#include <App/Application.h>

#include "ToolBarPresenter.h"

using namespace Gui;

const char* ToolBarPresenter::layoutGroupName(LayoutGroup group)
{
    switch (group) {
        case LayoutGroup::Toolbars:
            return "Toolbars";
        case LayoutGroup::StatusBar:
            return "StatusBar";
        case LayoutGroup::MenuBarLeft:
            return "MenuBarLeft";
        case LayoutGroup::MenuBarRight:
            return "MenuBarRight";
    }
    return "Toolbars";
}

void ClassicToolBarPresenter::setToolBarVisible(QToolBar* toolbar, bool visible)
{
    if (toolbar) {
        toolbar->setVisible(visible);
    }
}

bool ClassicToolBarPresenter::isToolBarVisible(const QToolBar* toolbar) const
{
    return toolbar ? toolbar->isVisible() : false;
}

ParameterGrp::handle ClassicToolBarPresenter::layoutGroup(LayoutGroup group) const
{
    auto& mgr = App::GetApplication().GetUserParameter();
    const std::string path = std::string("BaseApp/MainWindow/") + layoutGroupName(group);
    return mgr.GetGroup(path.c_str());
}
