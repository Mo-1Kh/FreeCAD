// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <string>
#include <vector>

#include <FCGlobal.h>
#include <Base/Parameter.h>

#include "ToolBarPresenter.h"

class QWidget;

namespace Gui
{

class MainWindow;

/**
 * Coordinates user interface shell selection, startup crash-sentinel recovery,
 * per-shell layout parameter namespaces, and presenter installation.
 */
class GuiExport ShellManager
{
public:
    static constexpr const char* ClassicShellId = "Classic";
    static constexpr const char* ModernShellId = "Modern";

    enum class FallbackReason
    {
        None,
        CrashSentinel,
        InstallException,
        UnknownShell,
    };

    static ShellManager* instance();
    static void destruct();

    ShellManager(const ShellManager&) = delete;
    ShellManager& operator=(const ShellManager&) = delete;
    ShellManager(ShellManager&&) = delete;
    ShellManager& operator=(ShellManager&&) = delete;

    std::vector<std::string> availableShells() const;
    std::string normalizeShellId(const std::string& shellId) const;

    const std::string& activeShellId() const
    {
        return _activeShellId;
    }

    bool isClassicActive() const
    {
        return _activeShellId == ClassicShellId;
    }

    std::string configuredShellId() const;
    bool setConfiguredShell(const std::string& shellId);

    FallbackReason fallbackReason() const
    {
        return _fallbackReason;
    }

    void resolveStartupShell();
    void installForMainWindow(MainWindow* mainWindow);
    void markStartupComplete();
    void notifyFallbackIfInteractive(QWidget* parent);

    ParameterGrp::handle windowStateGroup() const;
    ParameterGrp::handle dockWindowsGroup() const;
    ParameterGrp::handle modernLayoutGroup(ToolBarPresenter::LayoutGroup group) const;

private:
    ShellManager() = default;
    ~ShellManager() = default;

    void fallbackToClassic(MainWindow* mainWindow);
    static void flushUserParameters();

    static ShellManager* _instance;

    std::string _activeShellId {ClassicShellId};
    FallbackReason _fallbackReason {FallbackReason::None};
    bool _resolved {false};
    bool _cliOverrideActive {false};
    bool _sentinelArmed {false};
    bool _fallbackNotified {false};
};

}  // namespace Gui
