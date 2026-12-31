// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <optional>
#include <unordered_map>
#include <vector>

#include <QAbstractButton>
#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>

#include <FCGlobal.h>

class QAction;
class QEvent;
class QPaintEvent;

namespace Gui
{

class WorkbenchGroup;

namespace Detail
{
class WorkbenchPickerPopup;
}

struct WorkbenchPickerEntry
{
    QString workbenchId;
    QString title;
    QString description;
    QString cachedTabsSummary;
    QIcon icon;
    QPixmap cachedPixmap;
    bool isCurrent = false;
    std::optional<QColor> accentColor;
    QPointer<QAction> action;
};

/**
 * Ribbon workbench button and popup selector (Spec §4.2, Inspiration 3).
 *
 * Uses WorkbenchGroup::getEnabledWbActions() in the user's configured order,
 * triggers the shared WorkbenchGroup QAction on selection, displays cached tab
 * names for previously visited workbenches without loading unloaded modules,
 * and supports smooth pixel-level scrolling, keyboard navigation, and
 * type-to-filter.
 */
class GuiExport WorkbenchPicker: public QAbstractButton
{
    Q_OBJECT
    Q_PROPERTY(QString activeWorkbenchName READ activeWorkbenchName)
    Q_PROPERTY(QString activeWorkbenchTitle READ activeWorkbenchTitle)
    Q_PROPERTY(bool popupVisible READ isPopupVisible)

public:
    explicit WorkbenchPicker(QWidget* parent = nullptr);
    ~WorkbenchPicker() override;

    void setBaseIconExtent(int baseIconPx);
    int baseIconExtent() const
    {
        return _baseIconPx;
    }

    void syncActiveWorkbench(const QString& workbenchName = {});
    void recordCachedWorkbenchTabs(const QString& workbenchName, const QStringList& tabTitles);
    QString cachedTabsSummary(const QString& workbenchName) const;

    const QString& activeWorkbenchName() const
    {
        return _activeWorkbenchName;
    }

    const QString& activeWorkbenchTitle() const
    {
        return _activeWorkbenchTitle;
    }

    void setActiveAccentColor(std::optional<QColor> color);
    std::optional<QColor> activeAccentColor() const
    {
        return _activeAccentColor;
    }

    std::vector<WorkbenchPickerEntry> buildPopupEntries() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public Q_SLOTS:
    void togglePopup();
    void openPopup();
    void closePopup();
    bool isPopupVisible() const;

    void setFilterText(const QString& text);
    int visibleWorkbenchCount() const;
    QString visibleWorkbenchIdAt(int row) const;
    QString visibleWorkbenchTabsAt(int row) const;
    bool isVisibleWorkbenchCurrentAt(int row) const;
    int highlightedRow() const;
    bool activateHighlightedWorkbench();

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
    void bindWorkbenchGroup();
    void loadPersistedCachedTabs();
    void persistCachedTabs(const QString& workbenchName, const QStringList& tabTitles);
    Detail::WorkbenchPickerPopup* ensurePopup();

    QPointer<WorkbenchGroup> _wbGroup;
    QPointer<Detail::WorkbenchPickerPopup> _popup;
    bool _groupBound {false};

    QString _activeWorkbenchName;
    QString _activeWorkbenchTitle;
    QIcon _activeWorkbenchIcon;
    std::optional<QColor> _activeAccentColor;
    int _baseIconPx {24};

    std::unordered_map<QString, QStringList> _cachedTabsByWorkbench;
};

}  // namespace Gui
