// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>
#include <unordered_map>

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QPen>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStringList>
#include <QVBoxLayout>

#include <App/Application.h>
#include <Base/Parameter.h>

#include "MainWindow.h"
#include "Shell/Modern/RibbonPanel.h"
#include "Shell/Modern/RibbonTabBar.h"
#include "Shell/Modern/RibbonTheme.h"
#include "Shell/Modern/RibbonWidget.h"
#include "Shell/Modern/WorkbenchPicker.h"
#include "ToolBarAreaWidget.h"
#include "ToolBarManager.h"

namespace Gui
{

namespace
{

constexpr const char* SelectedTabsParamPath = "BaseApp/Preferences/Shells/Modern/UI/SelectedTabs";
constexpr int OuterMarginX = 6;
constexpr int OuterMarginY = 4;
constexpr int OuterSpacingX = 8;
constexpr int RightColumnSpacingY = 3;
constexpr int PanelSpacingX = 2;

bool isManagedToolBarCandidate(const MainWindow* mainWindow, const ToolBar* bar)
{
    if (!mainWindow || !bar) {
        return false;
    }
    QWidget* parent = bar->parentWidget();
    if (!parent) {
        return false;
    }
    if (auto* sb = mainWindow->findChild<QStatusBar*>(QString(), Qt::FindDirectChildrenOnly);
        sb && parent == sb) {
        return false;
    }
    return parent == mainWindow || qobject_cast<ToolBarAreaWidget*>(parent) != nullptr;
}

std::vector<QString> computePanelObjectKeys(const std::vector<PanelModel>& panels)
{
    std::unordered_map<QString, int> counts;
    for (const PanelModel& p : panels) {
        ++counts[p.sourceToolbar];
    }

    std::unordered_map<QString, int> seen;
    std::vector<QString> keys;
    keys.reserve(panels.size());

    for (std::size_t i = 0; i < panels.size(); ++i) {
        const QString base = panels[i].sourceToolbar.isEmpty() ? QStringLiteral("panel_%1").arg(i)
                                                               : panels[i].sourceToolbar;
        const int subIdx = seen[base]++;
        if (counts[panels[i].sourceToolbar] > 1) {
            keys.push_back(QStringLiteral("%1:%2").arg(base).arg(subIdx));
        }
        else {
            keys.push_back(base);
        }
    }
    return keys;
}

}  // namespace

namespace Detail
{

class RibbonTabPage final: public QWidget
{
public:
    explicit RibbonTabPage(const QString& tabId, QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("ModernRibbonTabPage:") + tabId);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void applyTabModel(
        const TabModel& tab,
        int baseIconPx,
        const std::unordered_map<QString, QToolBar*>& liveBarsByName
    )
    {
        _baseIconPx = baseIconPx;
        const std::vector<QString> desiredKeys = computePanelObjectKeys(tab.panels);

        std::unordered_map<QString, RibbonPanel*> existingByKey;
        for (std::size_t i = 0; i < _panels.size() && i < _panelKeys.size(); ++i) {
            if (_panels[i]) {
                existingByKey.emplace(_panelKeys[i], _panels[i]);
            }
        }

        std::vector<RibbonPanel*> nextPanels;
        nextPanels.reserve(tab.panels.size());

        for (std::size_t i = 0; i < tab.panels.size(); ++i) {
            const QString& key = desiredKeys[i];
            RibbonPanel* panel = nullptr;
            if (const auto it = existingByKey.find(key); it != existingByKey.end()) {
                panel = it->second;
                existingByKey.erase(it);
            }
            else {
                panel = new RibbonPanel(key, this);
            }

            panel->applyPanelModel(tab.panels[i], tab.title, baseIconPx, liveBarsByName);
            panel->setShowTrailingDivider(i + 1 < tab.panels.size());
            panel->show();
            nextPanels.push_back(panel);
        }

        for (const auto& [unusedKey, orphanPanel] : existingByKey) {
            Q_UNUSED(unusedKey);
            if (orphanPanel) {
                orphanPanel->hide();
                orphanPanel->deleteLater();
            }
        }

        _panels = std::move(nextPanels);
        _panelKeys = desiredKeys;
        relayoutPanels();
    }

    void updateBaseIconExtent(int baseIconPx)
    {
        if (_baseIconPx == baseIconPx) {
            return;
        }
        _baseIconPx = baseIconPx;
        for (RibbonPanel* panel : _panels) {
            if (panel) {
                panel->setBaseIconExtent(baseIconPx);
            }
        }
        relayoutPanels();
    }

    void relayoutPanels()
    {
        if (_panels.empty()) {
            return;
        }

        std::vector<RibbonPanelWidthHints> hints;
        hints.reserve(_panels.size());
        for (const RibbonPanel* panel : _panels) {
            hints.push_back(panel->widthHints());
        }

        const int availW = std::max(1, width());
        const std::vector<RibbonPanelDisplayMode> modes
            = solveRibbonCollapseModes(hints, availW, PanelSpacingX);

        int x = 0;
        const int h = std::max(height(), RibbonPanel::canonicalPanelHeight(_baseIconPx, font()));
        for (std::size_t i = 0; i < _panels.size(); ++i) {
            RibbonPanel* panel = _panels[i];
            panel->setDisplayMode(modes[i]);
            const int pw = panel->sizeHintForMode(modes[i]).width();
            panel->setGeometry(x, 0, pw, h);
            x += pw + PanelSpacingX;
        }
    }

    QSize sizeHint() const override
    {
        int totalW = 0;
        for (std::size_t i = 0; i < _panels.size(); ++i) {
            if (i > 0) {
                totalW += PanelSpacingX;
            }
            totalW += _panels[i]->sizeHintForMode(RibbonPanelDisplayMode::Large).width();
        }
        return {std::max(64, totalW), RibbonPanel::canonicalPanelHeight(_baseIconPx, font())};
    }

    QSize minimumSizeHint() const override
    {
        int minW = 48;
        if (!_panels.empty()) {
            minW = _panels.front()->sizeHintForMode(RibbonPanelDisplayMode::Collapsed).width();
        }
        return {minW, RibbonPanel::canonicalPanelHeight(_baseIconPx, font())};
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        relayoutPanels();
    }

    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
            || event->type() == QEvent::LanguageChange) {
            relayoutPanels();
        }
        QWidget::changeEvent(event);
    }

private:
    std::vector<RibbonPanel*> _panels;
    std::vector<QString> _panelKeys;
    int _baseIconPx {24};
};

}  // namespace Detail

RibbonWidget::RibbonWidget(MainWindow* mainWindow, QWidget* parent)
    : QWidget(parent)
    , _mainWindow(mainWindow)
    , _lastBaseIconPx(currentBaseIconExtent())
{
    setObjectName(QStringLiteral("ModernRibbonWidget"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* outerLayout = new QHBoxLayout(this);
    outerLayout->setContentsMargins(OuterMarginX, OuterMarginY, OuterMarginX, OuterMarginY);
    outerLayout->setSpacing(OuterSpacingX);

    _workbenchPicker = new WorkbenchPicker(this);
    _workbenchPicker->setBaseIconExtent(_lastBaseIconPx);
    outerLayout->addWidget(_workbenchPicker, 0);

    auto* rightColumn = new QVBoxLayout();
    rightColumn->setContentsMargins(0, 0, 0, 0);
    rightColumn->setSpacing(RightColumnSpacingY);

    auto* tabRowLayout = new QHBoxLayout();
    tabRowLayout->setContentsMargins(0, 0, 0, 0);
    tabRowLayout->setSpacing(6);

    _tabBar = new RibbonTabBar(this);
    tabRowLayout->addWidget(_tabBar, 1);
    rightColumn->addLayout(tabRowLayout);

    _panelRow = new QWidget(this);
    _panelRow->setObjectName(QStringLiteral("ModernRibbonPanelRow"));
    _panelRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* panelRowLayout = new QHBoxLayout(_panelRow);
    panelRowLayout->setContentsMargins(0, 0, 0, 0);
    panelRowLayout->setSpacing(PanelSpacingX);

    _panelArea = new QWidget(_panelRow);
    _panelArea->setObjectName(QStringLiteral("ModernRibbonPanelArea"));
    _panelArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    _panelArea->installEventFilter(this);
    panelRowLayout->addWidget(_panelArea, 1);

    _whatsThisPanel = new RibbonPanel(QStringLiteral("Help"), _panelRow);
    _whatsThisPanel->setShowLeadingDivider(true);
    _whatsThisPanel->setShowTrailingDivider(false);
    _whatsThisPanel->hide();
    panelRowLayout->addWidget(_whatsThisPanel, 0);

    updatePanelAreaFixedHeight();
    rightColumn->addWidget(_panelRow);

    outerLayout->addLayout(rightColumn, 1);

    if (_mainWindow) {
        _mainWindow->installEventFilter(this);
    }

    connect(_tabBar, &RibbonTabBar::currentIndexChanged, this, &RibbonWidget::onTabBarIndexChanged);
}

RibbonWidget::~RibbonWidget()
{
    if (_mainWindow) {
        _mainWindow->removeEventFilter(this);
    }
    if (_panelArea) {
        _panelArea->removeEventFilter(this);
    }
    for (WorkbenchCacheEntry& entry : _lruWorkbenches) {
        destroyEntryPages(entry);
    }
}

int RibbonWidget::currentBaseIconExtent() const
{
    const int configured = ToolBarManager::getInstance()->toolBarIconSize();
    return std::max(16, configured > 0 ? configured : 24);
}

void RibbonWidget::updatePanelAreaFixedHeight()
{
    const int panelH = RibbonPanel::canonicalPanelHeight(_lastBaseIconPx, font());
    if (_panelRow) {
        _panelRow->setFixedHeight(panelH);
    }
    if (_panelArea) {
        _panelArea->setFixedHeight(panelH);
    }
    if (_whatsThisPanel) {
        _whatsThisPanel->setFixedHeight(panelH);
    }
}

void RibbonWidget::applyWhatsThisModel(
    bool hasWhatsThis,
    const QString& label,
    const std::unordered_map<QString, QToolBar*>& liveBarsByName
)
{
    if (!_whatsThisPanel) {
        return;
    }

    if (!hasWhatsThis) {
        _whatsThisPanel->hide();
        return;
    }

    const QString effectiveLabel = label.isEmpty() ? QCoreApplication::translate("Workbench", "Help")
                                                   : label;

    PanelModel helpPanel;
    helpPanel.label = effectiveLabel;
    helpPanel.sourceToolbar = QStringLiteral("Help");
    helpPanel.commands = {QStringLiteral("Std_WhatsThis")};

    PanelItem item;
    item.kind = PanelItem::Kind::Command;
    item.commandName = QStringLiteral("Std_WhatsThis");
    item.sourceToolbar = QStringLiteral("Help");
    item.actionIndex = 0;
    helpPanel.items.push_back(std::move(item));

    _whatsThisPanel->applyPanelModel(helpPanel, effectiveLabel, _lastBaseIconPx, liveBarsByName);
    updateWhatsThisDisplayMode();
    _whatsThisPanel->show();
}

void RibbonWidget::updateWhatsThisDisplayMode()
{
    if (!_whatsThisPanel || _whatsThisPanel->isHidden()) {
        return;
    }
    const int availRowW = (_panelRow && _panelRow->width() > 0) ? _panelRow->width() : 0;
    const int pageLargeW = _visiblePage ? _visiblePage->sizeHint().width() : 0;
    const int whatsThisLargeW = _whatsThisPanel->sizeHintForMode(RibbonPanelDisplayMode::Large).width();

    const bool fitsLarge = (availRowW <= 0)
        || (pageLargeW + PanelSpacingX + whatsThisLargeW <= availRowW);
    const RibbonPanelDisplayMode targetMode = fitsLarge ? RibbonPanelDisplayMode::Large
                                                        : RibbonPanelDisplayMode::IconOnly;
    _whatsThisPanel->setDisplayMode(targetMode);
    _whatsThisPanel->setFixedWidth(_whatsThisPanel->sizeHintForMode(targetMode).width());
}

RibbonWidget::WorkbenchCacheEntry& RibbonWidget::touchWorkbenchEntry(const QString& workbenchKey)
{
    for (auto it = _lruWorkbenches.begin(); it != _lruWorkbenches.end(); ++it) {
        if (it->workbenchKey == workbenchKey) {
            if (it != _lruWorkbenches.begin()) {
                _lruWorkbenches.splice(_lruWorkbenches.begin(), _lruWorkbenches, it);
            }
            return _lruWorkbenches.front();
        }
    }

    if (_lruWorkbenches.size() >= MaxCachedWorkbenches) {
        WorkbenchCacheEntry& evicted = _lruWorkbenches.back();
        if (_visiblePage && _visiblePage->parentWidget() == _panelArea) {
            for (const TabSlot& slot : evicted.tabs) {
                if (slot.page == _visiblePage) {
                    _visiblePage->hide();
                    _visiblePage = nullptr;
                }
            }
        }
        destroyEntryPages(evicted);
        _lruWorkbenches.pop_back();
    }

    WorkbenchCacheEntry created;
    created.workbenchKey = workbenchKey;
    created.selectedTabId = loadPersistedSelectedTab(workbenchKey);
    _lruWorkbenches.push_front(std::move(created));
    return _lruWorkbenches.front();
}

void RibbonWidget::destroyEntryPages(WorkbenchCacheEntry& entry)
{
    for (TabSlot& slot : entry.tabs) {
        if (slot.page) {
            slot.page->hide();
            delete slot.page.data();
        }
    }
    entry.tabs.clear();
}

void RibbonWidget::applyModel(
    const ShellModel& model,
    const std::unordered_map<QString, QToolBar*>& liveBarsByName
)
{
    const int baseIconPx = currentBaseIconExtent();
    const bool iconSizeChanged = (baseIconPx != _lastBaseIconPx);
    if (iconSizeChanged) {
        _lastBaseIconPx = baseIconPx;
        _workbenchPicker->setBaseIconExtent(baseIconPx);
        updatePanelAreaFixedHeight();
        for (WorkbenchCacheEntry& cached : _lruWorkbenches) {
            for (TabSlot& slot : cached.tabs) {
                slot.dirty = true;
            }
        }
    }

    _workbenchPicker->syncActiveWorkbench(model.workbenchName);
    applyWhatsThisModel(model.hasWhatsThis, model.whatsThisLabel, liveBarsByName);

    if (!model.workbenchName.isEmpty() && !model.tabs.empty()) {
        QStringList nonContextualTitles;
        for (const TabModel& tab : model.tabs) {
            if (!tab.isContextual && !tab.title.isEmpty()) {
                nonContextualTitles.push_back(tab.title);
            }
        }
        if (!nonContextualTitles.isEmpty()) {
            _workbenchPicker->recordCachedWorkbenchTabs(model.workbenchName, nonContextualTitles);
        }
    }

    const QString wbKey = model.workbenchName.isEmpty() ? QStringLiteral("__none__")
                                                        : model.workbenchName;
    _activeWorkbenchKey = wbKey;

    WorkbenchCacheEntry& entry = touchWorkbenchEntry(wbKey);

    std::unordered_map<QString, TabSlot> previousById;
    for (TabSlot& oldSlot : entry.tabs) {
        previousById.emplace(oldSlot.model.id, std::move(oldSlot));
    }

    std::vector<TabSlot> nextSlots;
    nextSlots.reserve(model.tabs.size());
    bool hasContextualNow = false;
    QString firstContextualId;

    for (const TabModel& tab : model.tabs) {
        if (tab.isContextual) {
            hasContextualNow = true;
            if (firstContextualId.isEmpty()) {
                firstContextualId = tab.id;
            }
        }

        if (const auto it = previousById.find(tab.id); it != previousById.end()) {
            TabSlot reused = std::move(it->second);
            previousById.erase(it);

            const bool hasForeign
                = std::any_of(tab.panels.begin(), tab.panels.end(), [](const PanelModel& p) {
                      return std::any_of(p.items.begin(), p.items.end(), [](const PanelItem& item) {
                          return item.kind == PanelItem::Kind::ForeignAction;
                      });
                  });

            if (!(reused.model == tab) || iconSizeChanged || hasForeign) {
                reused.model = tab;
                reused.dirty = true;
            }
            nextSlots.push_back(std::move(reused));
        }
        else {
            TabSlot fresh;
            fresh.model = tab;
            fresh.page = nullptr;
            fresh.dirty = true;
            nextSlots.push_back(std::move(fresh));
        }
    }

    for (auto& [unusedId, orphanSlot] : previousById) {
        Q_UNUSED(unusedId);
        if (orphanSlot.page) {
            if (_visiblePage == orphanSlot.page) {
                _visiblePage = nullptr;
            }
            orphanSlot.page->hide();
            orphanSlot.page->deleteLater();
        }
    }

    entry.tabs = std::move(nextSlots);

    // Contextual tab auto-select on enter and previous-tab restore on leave (T4)
    if (hasContextualNow && !entry.hadContextualTabs) {
        entry.preContextualTabId = entry.selectedTabId;
        entry.selectedTabId = firstContextualId;
    }
    else if (!hasContextualNow && entry.hadContextualTabs && !entry.preContextualTabId.isEmpty()) {
        entry.selectedTabId = entry.preContextualTabId;
        entry.preContextualTabId.clear();
    }
    entry.hadContextualTabs = hasContextualNow;

    int selectedIndex = -1;
    for (std::size_t i = 0; i < entry.tabs.size(); ++i) {
        if (entry.tabs[i].model.id == entry.selectedTabId) {
            selectedIndex = static_cast<int>(i);
            break;
        }
    }
    if (selectedIndex < 0 && !entry.tabs.empty()) {
        selectedIndex = 0;
        entry.selectedTabId = entry.tabs[0].model.id;
    }
    if (entry.tabs.empty()) {
        entry.selectedTabId.clear();
    }

    std::vector<RibbonTabItem> tabItems;
    tabItems.reserve(entry.tabs.size());
    for (const TabSlot& slot : entry.tabs) {
        RibbonTabItem item;
        item.id = slot.model.id;
        item.title = slot.model.title;
        item.isContextual = slot.model.isContextual;
        item.isShared = slot.model.isShared;
        tabItems.push_back(std::move(item));
    }

    {
        QSignalBlocker block(_tabBar);
        _tabBar->setTabs(tabItems, selectedIndex);
    }

    showMaterializedTab(entry, selectedIndex, liveBarsByName);
    updateGeometry();
    update();
}

void RibbonWidget::showMaterializedTab(
    WorkbenchCacheEntry& entry,
    int tabIndex,
    const std::unordered_map<QString, QToolBar*>& liveBarsByName
)
{
    if (tabIndex < 0 || tabIndex >= static_cast<int>(entry.tabs.size())) {
        if (_visiblePage) {
            _visiblePage->hide();
            _visiblePage = nullptr;
        }
        return;
    }

    TabSlot& slot = entry.tabs[static_cast<std::size_t>(tabIndex)];
    if (!slot.page) {
        slot.page = new Detail::RibbonTabPage(slot.model.id, _panelArea);
        slot.dirty = true;
    }

    if (slot.dirty) {
        slot.page->applyTabModel(slot.model, _lastBaseIconPx, liveBarsByName);
        slot.dirty = false;
    }
    else {
        slot.page->updateBaseIconExtent(_lastBaseIconPx);
    }

    if (_visiblePage && _visiblePage != slot.page) {
        _visiblePage->hide();
    }

    _visiblePage = slot.page;
    updateWhatsThisDisplayMode();
    if (_panelRow && _panelRow->layout()) {
        _panelRow->layout()->activate();
    }
    _visiblePage->setGeometry(_panelArea->rect());
    _visiblePage->show();
    _visiblePage->relayoutPanels();
}

void RibbonWidget::onTabBarIndexChanged(int index)
{
    if (_lruWorkbenches.empty() || _lruWorkbenches.front().workbenchKey != _activeWorkbenchKey) {
        return;
    }

    WorkbenchCacheEntry& entry = _lruWorkbenches.front();
    if (index < 0 || index >= static_cast<int>(entry.tabs.size())) {
        showMaterializedTab(entry, -1, {});
        return;
    }

    const TabModel& selectedTab = entry.tabs[static_cast<std::size_t>(index)].model;
    entry.selectedTabId = selectedTab.id;
    if (!selectedTab.isContextual) {
        persistSelectedTab(entry.workbenchKey, selectedTab.id);
    }

    showMaterializedTab(entry, index, collectLiveBarsByName());
}

std::unordered_map<QString, QToolBar*> RibbonWidget::collectLiveBarsByName() const
{
    std::unordered_map<QString, QToolBar*> liveBarsByName;
    if (!_mainWindow) {
        return liveBarsByName;
    }
    for (ToolBar* bar : _mainWindow->findChildren<ToolBar*>()) {
        if (isManagedToolBarCandidate(_mainWindow, bar) && !bar->objectName().isEmpty()) {
            liveBarsByName.emplace(bar->objectName(), bar);
        }
    }
    return liveBarsByName;
}

QString RibbonWidget::loadPersistedSelectedTab(const QString& workbenchKey) const
{
    if (workbenchKey.isEmpty()) {
        return {};
    }

    auto& userParam = App::GetApplication().GetUserParameter();
    if (!userParam.HasGroup("BaseApp")) {
        return {};
    }
    ParameterGrp::handle hBase = userParam.GetGroup("BaseApp");
    if (!hBase->HasGroup("Preferences")) {
        return {};
    }
    ParameterGrp::handle hPrefs = hBase->GetGroup("Preferences");
    if (!hPrefs->HasGroup("Shells")) {
        return {};
    }
    ParameterGrp::handle hShells = hPrefs->GetGroup("Shells");
    if (!hShells->HasGroup("Modern")) {
        return {};
    }
    ParameterGrp::handle hModern = hShells->GetGroup("Modern");
    if (!hModern->HasGroup("UI")) {
        return {};
    }
    ParameterGrp::handle hUi = hModern->GetGroup("UI");
    if (!hUi->HasGroup("SelectedTabs")) {
        return {};
    }

    ParameterGrp::handle hSelected = hUi->GetGroup("SelectedTabs");
    const QByteArray keyUtf8 = workbenchKey.toUtf8();
    return QString::fromUtf8(hSelected->GetASCII(keyUtf8.constData(), "").c_str());
}

void RibbonWidget::persistSelectedTab(const QString& workbenchKey, const QString& tabId) const
{
    if (workbenchKey.isEmpty() || tabId.isEmpty()) {
        return;
    }

    ParameterGrp::handle hSelected = App::GetApplication().GetUserParameter().GetGroup(
        SelectedTabsParamPath
    );
    const QByteArray keyUtf8 = workbenchKey.toUtf8();
    const QByteArray valUtf8 = tabId.toUtf8();
    if (hSelected->GetASCII(keyUtf8.constData(), "") != valUtf8.toStdString()) {
        hSelected->SetASCII(keyUtf8.constData(), valUtf8.constData());
    }
}

int RibbonWidget::materializedTabCount() const
{
    if (_lruWorkbenches.empty() || _lruWorkbenches.front().workbenchKey != _activeWorkbenchKey) {
        return 0;
    }
    int count = 0;
    for (const TabSlot& slot : _lruWorkbenches.front().tabs) {
        if (slot.page) {
            ++count;
        }
    }
    return count;
}

bool RibbonWidget::isWorkbenchCached(const QString& workbenchName) const
{
    const QString key = workbenchName.isEmpty() ? QStringLiteral("__none__") : workbenchName;
    return std::any_of(
        _lruWorkbenches.begin(),
        _lruWorkbenches.end(),
        [&](const WorkbenchCacheEntry& e) { return e.workbenchKey == key; }
    );
}

bool RibbonWidget::isTabMaterialized(int tabIndex) const
{
    if (_lruWorkbenches.empty() || _lruWorkbenches.front().workbenchKey != _activeWorkbenchKey) {
        return false;
    }
    const auto& tabs = _lruWorkbenches.front().tabs;
    if (tabIndex < 0 || tabIndex >= static_cast<int>(tabs.size())) {
        return false;
    }
    return tabs[static_cast<std::size_t>(tabIndex)].page != nullptr;
}

QWidget* RibbonWidget::activeTabPage() const
{
    return _visiblePage.data();
}

QSize RibbonWidget::sizeHint() const
{
    const int tabH = _tabBar ? _tabBar->sizeHint().height() : 30;
    const int panelH = _panelRow ? _panelRow->height()
                                 : RibbonPanel::canonicalPanelHeight(_lastBaseIconPx, font());
    const int rightH = tabH + RightColumnSpacingY + panelH;
    const int pickerH = _workbenchPicker ? _workbenchPicker->sizeHint().height() : rightH;
    const int totalH = std::max(rightH, pickerH) + OuterMarginY * 2;

    const int pickerW = _workbenchPicker ? _workbenchPicker->sizeHint().width() : 96;
    const int pageW = _visiblePage ? _visiblePage->sizeHint().width() : 400;
    const int whatsThisW = (_whatsThisPanel && !_whatsThisPanel->isHidden())
        ? (_whatsThisPanel->sizeHintForMode(RibbonPanelDisplayMode::Large).width() + PanelSpacingX)
        : 0;
    const int tabW = _tabBar ? _tabBar->sizeHint().width() : 200;
    const int totalW = pickerW + OuterSpacingX + std::max(pageW + whatsThisW, tabW)
        + OuterMarginX * 2;
    return {totalW, totalH};
}

QSize RibbonWidget::minimumSizeHint() const
{
    const int totalH = sizeHint().height();
    const int pickerW = _workbenchPicker ? _workbenchPicker->minimumSizeHint().width() : 86;
    const int pageMinW = _visiblePage ? _visiblePage->minimumSizeHint().width() : 48;
    const int whatsThisMinW = (_whatsThisPanel && !_whatsThisPanel->isHidden())
        ? (_whatsThisPanel->sizeHintForMode(RibbonPanelDisplayMode::IconOnly).width() + PanelSpacingX)
        : 0;
    const int tabMinW = _tabBar ? _tabBar->minimumSizeHint().width() : 96;
    return {
        pickerW + OuterSpacingX + std::max(pageMinW + whatsThisMinW, tabMinW) + OuterMarginX * 2,
        totalH
    };
}

bool RibbonWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == _mainWindow && _tabBar) {
        if (event->type() == QEvent::EnterWhatsThisMode) {
            _tabBar->setWhatsThisNavigationActive(true);
        }
        else if (event->type() == QEvent::LeaveWhatsThisMode) {
            _tabBar->setWhatsThisNavigationActive(false);
        }
    }
    else if (watched == _panelArea && event->type() == QEvent::Resize) {
        if (_visiblePage && _panelArea) {
            _visiblePage->setGeometry(_panelArea->rect());
            _visiblePage->relayoutPanels();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void RibbonWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    const RibbonThemeColors theme = RibbonThemeColors::resolve(this);

    painter.fillRect(rect(), theme.ribbonBackground);

    if (_panelRow) {
        const QRect panelBgRect(
            _panelRow->x() - 2,
            _panelRow->y() - 1,
            _panelRow->width() + 4,
            _panelRow->height() + 2
        );
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme.panelBackground);
        painter.drawRoundedRect(QRectF(panelBgRect), 5.0, 5.0);
    }

    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(theme.borderColor, 1.0));
    painter.drawLine(0, height() - 1, width(), height() - 1);
}

void RibbonWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateWhatsThisDisplayMode();
    if (_visiblePage && _panelArea) {
        _visiblePage->setGeometry(_panelArea->rect());
        _visiblePage->relayoutPanels();
    }
}

void RibbonWidget::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
        || event->type() == QEvent::PaletteChange || event->type() == QEvent::LanguageChange) {
        _lastBaseIconPx = currentBaseIconExtent();
        if (_workbenchPicker) {
            _workbenchPicker->setBaseIconExtent(_lastBaseIconPx);
        }
        if (_whatsThisPanel) {
            _whatsThisPanel->setBaseIconExtent(_lastBaseIconPx);
            updateWhatsThisDisplayMode();
        }
        updatePanelAreaFixedHeight();
        if (_visiblePage && _panelArea) {
            _visiblePage->setGeometry(_panelArea->rect());
            _visiblePage->relayoutPanels();
        }
        updateGeometry();
        update();
    }
    QWidget::changeEvent(event);
}

}  // namespace Gui
