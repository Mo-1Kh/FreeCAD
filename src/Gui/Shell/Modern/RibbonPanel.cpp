// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>
#include <cmath>

#include <QAbstractButton>
#include <QAction>
#include <QActionEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QToolButton>

#include <Base/Tools.h>

#include "Action.h"
#include "Application.h"
#include "Command.h"
#include "Shell/Modern/RibbonPanel.h"
#include "Shell/Modern/RibbonTheme.h"

namespace Gui
{

namespace
{

constexpr int PanelLeftPadding = 6;
constexpr int PanelRightPadding = 7;
constexpr int PanelTopPadding = 3;
constexpr int PanelBottomPadding = 3;
constexpr int ButtonGapX = 3;
constexpr int ButtonGapY = 2;

int smallIconExtentFor(int baseIconPx)
{
    return std::max(14, (baseIconPx * 2) / 3);
}

void drawDownChevron(QPainter& painter, const QPointF& center, const QColor& color)
{
    painter.save();
    painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    path.moveTo(center.x() - 3.0, center.y() - 1.5);
    path.lineTo(center.x(), center.y() + 1.8);
    path.lineTo(center.x() + 3.0, center.y() - 1.5);
    painter.drawPath(path);
    painter.restore();
}

bool isExpandableToolActionGroup(const ActionGroup* group)
{
    if (!group) {
        return false;
    }
    if (qobject_cast<const WorkbenchGroup*>(group) != nullptr
        || qobject_cast<const RecentFilesAction*>(group) != nullptr
        || qobject_cast<const RecentMacrosAction*>(group) != nullptr
        || qobject_cast<const WindowAction*>(group) != nullptr) {
        return false;
    }
    return !group->actions().isEmpty();
}

class RibbonPanelCollapsedButton final: public QAbstractButton
{
public:
    explicit RibbonPanelCollapsedButton(RibbonPanel* owner)
        : QAbstractButton(owner)
        , _owner(owner)
    {
        setObjectName(QStringLiteral("ModernRibbonPanelCollapsed"));
        setFocusPolicy(Qt::TabFocus);
        setCursor(Qt::PointingHandCursor);
    }

    void setRepresentativeIcon(const QIcon& icon)
    {
        _repIcon = icon;
        update();
    }

    QSize sizeHint() const override
    {
        return {
            std::max(44, _owner->baseIconExtent() + 20),
            RibbonPanel::canonicalPanelHeight(_owner->baseIconExtent(), font())
        };
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        Q_UNUSED(event);

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const RibbonThemeColors theme = RibbonThemeColors::resolve(this);
        const QColor accent = _owner->accentColor().value_or(theme.neutralAccent);
        const bool menuOpen = _owner->isPanelMenuOpen();
        const bool hovered = underMouse() || isDown();

        const QRectF card = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
        if (menuOpen) {
            painter.setPen(QPen(accent, 1.0));
            painter.setBrush(RibbonThemeColors::blend(theme.panelBackground, accent, 0.22));
            painter.drawRoundedRect(card, 5.0, 5.0);
        }
        else {
            painter.setPen(QPen(theme.borderColor, 1.0));
            painter.setBrush(hovered ? theme.cardHoverBackground : theme.cardBackground);
            painter.drawRoundedRect(card, 5.0, 5.0);
        }

        if (hasFocus()) {
            painter.setPen(QPen(accent, 1.0, Qt::DotLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(card.adjusted(2.0, 2.0, -2.0, -2.0), 4.0, 4.0);
        }

        const int iconPx = _owner->baseIconExtent();
        const int totalContentH = iconPx + 10;
        const int iconY = std::max(5, (height() - totalContentH) / 2);
        if (!_repIcon.isNull()) {
            const QRect iconRect((width() - iconPx) / 2, iconY, iconPx, iconPx);
            _repIcon.paint(&painter, iconRect);
        }

        drawDownChevron(
            painter,
            QPointF(width() * 0.5, std::min<double>(height() - 7.0, iconY + iconPx + 7.5)),
            theme.textMuted
        );
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent* event) override
#else
    void enterEvent(QEvent* event) override
#endif
    {
        update();
        QAbstractButton::enterEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        update();
        QAbstractButton::leaveEvent(event);
    }

private:
    RibbonPanel* _owner;
    QIcon _repIcon;
};

}  // namespace

std::vector<RibbonPanelDisplayMode> solveRibbonCollapseModes(
    const std::vector<RibbonPanelWidthHints>& hints,
    int availableWidth,
    int spacing
)
{
    const std::size_t count = hints.size();
    std::vector<RibbonPanelDisplayMode> modes(count, RibbonPanelDisplayMode::Large);
    if (count == 0) {
        return modes;
    }

    int totalWidth = std::max(0, static_cast<int>(count) - 1) * std::max(0, spacing);
    for (const RibbonPanelWidthHints& h : hints) {
        totalWidth += h.large;
    }

    const RibbonPanelDisplayMode stages[] = {
        RibbonPanelDisplayMode::Small,
        RibbonPanelDisplayMode::IconOnly,
        RibbonPanelDisplayMode::Collapsed,
    };

    for (const RibbonPanelDisplayMode targetStage : stages) {
        if (totalWidth <= availableWidth) {
            break;
        }
        for (std::size_t rev = count; rev > 0; --rev) {
            if (totalWidth <= availableWidth) {
                break;
            }
            const std::size_t idx = rev - 1;
            const int currentW = hints[idx].widthFor(modes[idx]);
            const int candidateW = hints[idx].widthFor(targetStage);
            if (candidateW < currentW) {
                totalWidth -= (currentW - candidateW);
                modes[idx] = targetStage;
            }
        }
    }

    return modes;
}

RibbonPanel::RibbonPanel(const QString& panelObjectKey, QWidget* parent)
    : QToolBar(parent)
{
    setObjectName(QStringLiteral("ShellPanel:") + panelObjectKey);
    setMovable(false);
    setFloatable(false);
    setContextMenuPolicy(Qt::PreventContextMenu);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    if (QAction* toggle = toggleViewAction()) {
        toggle->setVisible(false);
    }

    _collapsedButton = new RibbonPanelCollapsedButton(this);
    _collapsedButton->hide();

    connect(_collapsedButton, &QAbstractButton::clicked, this, &RibbonPanel::openPanelMenu);
}

int RibbonPanel::canonicalPanelHeight(int baseIconPx, const QFont& font)
{
    const QFontMetrics fm(font);
    const int iconExtent = std::max(16, baseIconPx);
    const int commandAreaHeight = iconExtent + fm.height() + 18;
    return PanelTopPadding + commandAreaHeight + PanelBottomPadding;
}

void RibbonPanel::applyPanelModel(
    const PanelModel& model,
    const QString& fallbackLabel,
    int baseIconPx,
    const std::unordered_map<QString, QToolBar*>& liveBarsByName
)
{
    _sourceToolbar = model.sourceToolbar;
    const int clampedIcon = std::max(16, baseIconPx);
    const bool iconChanged = (_baseIconPx != clampedIcon);
    _baseIconPx = clampedIcon;

    bool foreignPointersChanged = false;
    if (model.items == _items) {
        std::size_t foreignCursor = 0;
        for (const PanelItem& item : model.items) {
            if (item.kind != PanelItem::Kind::ForeignAction) {
                continue;
            }
            QAction* expected = nullptr;
            if (const auto barIt = liveBarsByName.find(item.sourceToolbar);
                barIt != liveBarsByName.end() && barIt->second) {
                const QList<QAction*> acts = barIt->second->actions();
                if (item.actionIndex >= 0 && item.actionIndex < acts.size()) {
                    expected = acts.at(item.actionIndex);
                }
            }
            if (foreignCursor >= _resolvedForeignActions.size()
                || _resolvedForeignActions[foreignCursor].data() != expected) {
                foreignPointersChanged = true;
                break;
            }
            ++foreignCursor;
        }
    }

    const bool itemsChanged = (model.items != _items) || foreignPointersChanged;
    setPanelLabel(model.label, fallbackLabel);

    if (itemsChanged) {
        rebuildActions(model.items, liveBarsByName);
    }
    else if (iconChanged) {
        invalidateSizeCache();
        applyButtonStyleForMode(_displayMode);
        layoutChildren();
        updateGeometry();
        update();
    }
}

void RibbonPanel::setPanelLabel(const QString& label, const QString& fallbackLabel)
{
    const QString cleanFallback = fallbackLabel.isEmpty() ? _sourceToolbar : fallbackLabel;
    if (_panelLabel == label && _fallbackLabel == cleanFallback) {
        return;
    }

    _panelLabel = label;
    _fallbackLabel = cleanFallback;

    const QString collapsedText = effectiveCollapsedLabel();
    _collapsedButton->setText(collapsedText);
    _collapsedButton->setAccessibleName(collapsedText);
    _collapsedButton->setToolTip(
        QCoreApplication::translate("Gui::Shell", "Shows %1 commands").arg(collapsedText)
    );

    setWindowTitle(collapsedText);
    setAccessibleName(collapsedText);

    invalidateSizeCache();
    layoutChildren();
    updateGeometry();
    update();
}

void RibbonPanel::setBaseIconExtent(int baseIconPx)
{
    const int clamped = std::max(16, baseIconPx);
    if (_baseIconPx == clamped) {
        return;
    }
    _baseIconPx = clamped;
    invalidateSizeCache();
    applyButtonStyleForMode(_displayMode);
    layoutChildren();
    updateGeometry();
    update();
}

void RibbonPanel::setShowLeadingDivider(bool show)
{
    if (_showLeadingDivider == show) {
        return;
    }
    _showLeadingDivider = show;
    update();
}

void RibbonPanel::setShowTrailingDivider(bool show)
{
    if (_showTrailingDivider == show) {
        return;
    }
    _showTrailingDivider = show;
    update();
}

void RibbonPanel::setAccentColor(std::optional<QColor> color)
{
    if (_accentColor == color) {
        return;
    }
    _accentColor = color;
    _collapsedButton->update();
    update();
}

void RibbonPanel::setDisplayMode(RibbonPanelDisplayMode mode)
{
    if (_displayMode == mode) {
        return;
    }
    _displayMode = mode;
    applyButtonStyleForMode(_displayMode);
    layoutChildren();
    updateGeometry();
    update();
}

void RibbonPanel::rebuildActions(
    const std::vector<PanelItem>& items,
    const std::unordered_map<QString, QToolBar*>& liveBarsByName
)
{
    Base::StateLocker popLock(_populating);

    if (QLayout* tbLayout = layout()) {
        tbLayout->setEnabled(true);
    }

    clear();
    _items = items;
    _resolvedForeignActions.clear();
    _actionWidgets.clear();

    setIconSize(QSize(_baseIconPx, _baseIconPx));
    setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    if (Application::Instance) {
        CommandManager& cmdMgr = Application::Instance->commandManager();
        for (const PanelItem& item : _items) {
            switch (item.kind) {
                case PanelItem::Kind::Command: {
                    const QByteArray latin1 = item.commandName.toLatin1();
                    cmdMgr.addTo(latin1.constData(), this);
                    break;
                }
                case PanelItem::Kind::ForeignAction: {
                    QAction* foreign = nullptr;
                    if (const auto barIt = liveBarsByName.find(item.sourceToolbar);
                        barIt != liveBarsByName.end() && barIt->second) {
                        const QList<QAction*> sourceActions = barIt->second->actions();
                        if (item.actionIndex >= 0 && item.actionIndex < sourceActions.size()) {
                            foreign = sourceActions.at(item.actionIndex);
                        }
                    }
                    _resolvedForeignActions.emplace_back(foreign);
                    if (foreign) {
                        addAction(foreign);
                    }
                    break;
                }
            }
        }
    }

    for (QAction* act : actions()) {
        if (!act || act->isSeparator()) {
            continue;
        }
        if (QWidget* w = widgetForAction(act)) {
            _actionWidgets.emplace_back(w);
        }
    }

    if (auto* ext = findChild<QWidget*>(QStringLiteral("qt_toolbar_ext_button"))) {
        ext->hide();
    }
    if (QLayout* tbLayout = layout()) {
        tbLayout->setEnabled(false);
    }

    static_cast<RibbonPanelCollapsedButton*>(_collapsedButton)
        ->setRepresentativeIcon(representativeIcon());

    invalidateSizeCache();
    applyButtonStyleForMode(_displayMode);
    layoutChildren();
    updateGeometry();
    update();
}

QIcon RibbonPanel::representativeIcon() const
{
    for (QAction* act : actions()) {
        if (act && !act->isSeparator() && !act->icon().isNull()) {
            return act->icon();
        }
    }
    return {};
}

QString RibbonPanel::effectiveCollapsedLabel() const
{
    if (!_panelLabel.isEmpty()) {
        return _panelLabel;
    }
    if (!_fallbackLabel.isEmpty()) {
        return _fallbackLabel;
    }
    if (!_sourceToolbar.isEmpty()) {
        return _sourceToolbar;
    }
    return QCoreApplication::translate("Gui::Shell", "Tools");
}

void RibbonPanel::applyButtonStyleForMode(RibbonPanelDisplayMode mode)
{
    Qt::ToolButtonStyle style = Qt::ToolButtonTextUnderIcon;
    int iconPx = _baseIconPx;
    switch (mode) {
        case RibbonPanelDisplayMode::Large:
            style = Qt::ToolButtonTextUnderIcon;
            iconPx = _baseIconPx;
            break;
        case RibbonPanelDisplayMode::Small:
            style = Qt::ToolButtonTextBesideIcon;
            iconPx = smallIconExtentFor(_baseIconPx);
            break;
        case RibbonPanelDisplayMode::IconOnly:
            style = Qt::ToolButtonIconOnly;
            iconPx = smallIconExtentFor(_baseIconPx);
            break;
        case RibbonPanelDisplayMode::Collapsed:
            return;
    }

    const QSize iconSz(iconPx, iconPx);
    setIconSize(iconSz);
    setToolButtonStyle(style);

    for (const QPointer<QWidget>& wPtr : _actionWidgets) {
        if (auto* tb = qobject_cast<QToolButton*>(wPtr.data())) {
            tb->setIconSize(iconSz);
            tb->setToolButtonStyle(style);
        }
    }
}

void RibbonPanel::invalidateSizeCache()
{
    _sizeCacheValid = false;
}

void RibbonPanel::ensureSizeCache() const
{
    if (_sizeCacheValid) {
        return;
    }

    Base::StateLocker measureLock(_measuringCache);
    auto* self = const_cast<RibbonPanel*>(this);
    const bool wasUpdatesEnabled = self->updatesEnabled();
    self->setUpdatesEnabled(false);

    const RibbonPanelDisplayMode savedMode = _displayMode;
    const int fixedPanelH = canonicalPanelHeight(_baseIconPx, font());
    const int padX = PanelLeftPadding + PanelRightPadding;

    auto measureSingleRowMode = [&](RibbonPanelDisplayMode mode) -> ModeLayoutMetrics {
        self->applyButtonStyleForMode(mode);
        ModeLayoutMetrics out;
        int rowW = 0;
        int maxBtnH = 0;
        for (const QPointer<QWidget>& wPtr : _actionWidgets) {
            QWidget* w = wPtr.data();
            if (!w) {
                continue;
            }
            const QSize sh = w->sizeHint();
            out.widgetSizes.push_back(sh);
            if (!out.widgetSizes.empty() && rowW > 0) {
                rowW += ButtonGapX;
            }
            rowW += sh.width();
            maxBtnH = std::max(maxBtnH, sh.height());
        }
        const int totalH = std::max(fixedPanelH, PanelTopPadding + maxBtnH + PanelBottomPadding);
        const int totalW = std::max(36, rowW + padX);
        out.panelSize = QSize(totalW, totalH);
        return out;
    };

    auto measureTwoRowMode = [&](RibbonPanelDisplayMode mode) -> ModeLayoutMetrics {
        self->applyButtonStyleForMode(mode);
        ModeLayoutMetrics out;
        for (const QPointer<QWidget>& wPtr : _actionWidgets) {
            QWidget* w = wPtr.data();
            if (!w) {
                continue;
            }
            out.widgetSizes.push_back(w->sizeHint());
        }

        int gridW = 0;
        for (std::size_t idx = 0; idx < out.widgetSizes.size(); idx += 2) {
            int colW = out.widgetSizes[idx].width();
            if (idx + 1 < out.widgetSizes.size()) {
                colW = std::max(colW, out.widgetSizes[idx + 1].width());
            }
            if (idx > 0) {
                gridW += ButtonGapX;
            }
            gridW += colW;
        }

        const int totalW = std::max(36, gridW + padX);
        out.panelSize = QSize(totalW, _largeMetrics.panelSize.height());
        return out;
    };

    _largeMetrics = measureSingleRowMode(RibbonPanelDisplayMode::Large);
    _smallMetrics = measureTwoRowMode(RibbonPanelDisplayMode::Small);
    _iconOnlyMetrics = measureTwoRowMode(RibbonPanelDisplayMode::IconOnly);
    _collapsedSize
        = QSize(_collapsedButton->sizeHint().width() + padX, _largeMetrics.panelSize.height());

    self->applyButtonStyleForMode(savedMode);
    if (wasUpdatesEnabled) {
        self->setUpdatesEnabled(true);
    }

    _sizeCacheValid = true;
}

RibbonPanelWidthHints RibbonPanel::widthHints() const
{
    ensureSizeCache();
    return {
        .large = _largeMetrics.panelSize.width(),
        .small = _smallMetrics.panelSize.width(),
        .iconOnly = _iconOnlyMetrics.panelSize.width(),
        .collapsed = _collapsedSize.width(),
    };
}

QSize RibbonPanel::sizeHintForMode(RibbonPanelDisplayMode mode) const
{
    ensureSizeCache();
    switch (mode) {
        case RibbonPanelDisplayMode::Large:
            return _largeMetrics.panelSize;
        case RibbonPanelDisplayMode::Small:
            return _smallMetrics.panelSize;
        case RibbonPanelDisplayMode::IconOnly:
            return _iconOnlyMetrics.panelSize;
        case RibbonPanelDisplayMode::Collapsed:
            return _collapsedSize;
    }
    return _largeMetrics.panelSize;
}

QSize RibbonPanel::sizeHint() const
{
    return sizeHintForMode(_displayMode);
}

QSize RibbonPanel::minimumSizeHint() const
{
    return sizeHintForMode(_displayMode);
}

void RibbonPanel::layoutChildren()
{
    if (_populating || _measuringCache) {
        return;
    }

    ensureSizeCache();

    if (auto* ext = findChild<QWidget*>(QStringLiteral("qt_toolbar_ext_button"))) {
        ext->hide();
    }

    const int panelW = std::max(width(), sizeHint().width());
    const int panelH = std::max(height(), sizeHint().height());
    const int cmdAreaH = std::max(24, panelH - PanelTopPadding - PanelBottomPadding);
    const int innerAvailW = std::max(16, panelW - PanelLeftPadding - PanelRightPadding);

    if (_displayMode == RibbonPanelDisplayMode::Collapsed) {
        for (const QPointer<QWidget>& wPtr : _actionWidgets) {
            if (QWidget* w = wPtr.data()) {
                w->hide();
            }
        }
        _collapsedButton->setGeometry(
            PanelLeftPadding,
            PanelTopPadding,
            innerAvailW,
            panelH - PanelTopPadding - PanelBottomPadding
        );
        _collapsedButton->show();
        return;
    }

    _collapsedButton->hide();

    std::vector<QWidget*> validWidgets;
    validWidgets.reserve(_actionWidgets.size());
    for (const QPointer<QWidget>& wPtr : _actionWidgets) {
        if (QWidget* w = wPtr.data()) {
            validWidgets.push_back(w);
        }
    }

    if (_displayMode == RibbonPanelDisplayMode::Large) {
        const auto& sizes = _largeMetrics.widgetSizes;
        int rowW = 0;
        for (std::size_t i = 0; i < validWidgets.size() && i < sizes.size(); ++i) {
            if (i > 0) {
                rowW += ButtonGapX;
            }
            rowW += sizes[i].width();
        }
        int x = PanelLeftPadding + std::max(0, (innerAvailW - rowW) / 2);
        for (std::size_t i = 0; i < validWidgets.size() && i < sizes.size(); ++i) {
            const int bw = sizes[i].width();
            validWidgets[i]->setGeometry(x, PanelTopPadding, bw, cmdAreaH);
            validWidgets[i]->show();
            x += bw + ButtonGapX;
        }
    }
    else {
        const auto& sizes = (_displayMode == RibbonPanelDisplayMode::Small)
            ? _smallMetrics.widgetSizes
            : _iconOnlyMetrics.widgetSizes;

        std::vector<int> colWidths;
        int gridW = 0;
        for (std::size_t i = 0; i < validWidgets.size() && i < sizes.size(); i += 2) {
            int colW = sizes[i].width();
            if (i + 1 < validWidgets.size() && i + 1 < sizes.size()) {
                colW = std::max(colW, sizes[i + 1].width());
            }
            if (!colWidths.empty()) {
                gridW += ButtonGapX;
            }
            colWidths.push_back(colW);
            gridW += colW;
        }

        const int rowH = std::max(14, (cmdAreaH - ButtonGapY) / 2);
        int x = PanelLeftPadding + std::max(0, (innerAvailW - gridW) / 2);

        for (std::size_t col = 0; col < colWidths.size(); ++col) {
            const std::size_t topIdx = col * 2;
            const std::size_t botIdx = topIdx + 1;
            const int colW = colWidths[col];

            if (validWidgets.size() == 1) {
                const int singleH = std::min(cmdAreaH, std::max(rowH, sizes[0].height()));
                const int singleY = PanelTopPadding + (cmdAreaH - singleH) / 2;
                validWidgets[0]->setGeometry(x, singleY, colW, singleH);
                validWidgets[0]->show();
            }
            else {
                validWidgets[topIdx]->setGeometry(x, PanelTopPadding, colW, rowH);
                validWidgets[topIdx]->show();
                if (botIdx < validWidgets.size()) {
                    validWidgets[botIdx]->setGeometry(x, PanelTopPadding + rowH + ButtonGapY, colW, rowH);
                    validWidgets[botIdx]->show();
                }
            }
            x += colW + ButtonGapX;
        }
    }
}

void RibbonPanel::populatePanelMenu(QMenu* menu) const
{
    if (!menu || !Application::Instance) {
        return;
    }

    CommandManager& cmdMgr = Application::Instance->commandManager();
    std::size_t foreignCursor = 0;

    for (const PanelItem& item : _items) {
        switch (item.kind) {
            case PanelItem::Kind::Command: {
                const QByteArray latin1 = item.commandName.toLatin1();
                Command* cmd = cmdMgr.getCommandByName(latin1.constData());
                if (!cmd) {
                    break;
                }
                Action* actWrapper = cmd->getAction();
                if (!actWrapper) {
                    cmdMgr.addTo(latin1.constData(), menu);
                    break;
                }

                if (auto* group = qobject_cast<ActionGroup*>(actWrapper);
                    isExpandableToolActionGroup(group)) {
                    if (!menu->actions().isEmpty() && !menu->actions().constLast()->isSeparator()) {
                        menu->addSeparator();
                    }
                    for (QAction* subAct : group->actions()) {
                        if (subAct && subAct->isVisible()) {
                            menu->addAction(subAct);
                        }
                    }
                    menu->addSeparator();
                }
                else {
                    actWrapper->addTo(menu);
                }
                break;
            }
            case PanelItem::Kind::ForeignAction: {
                if (foreignCursor < _resolvedForeignActions.size()) {
                    if (QAction* foreign = _resolvedForeignActions[foreignCursor].data()) {
                        menu->addAction(foreign);
                    }
                }
                ++foreignCursor;
                break;
            }
        }
    }

    while (!menu->actions().isEmpty() && menu->actions().constLast()->isSeparator()) {
        QAction* trailingSep = menu->actions().constLast();
        menu->removeAction(trailingSep);
        trailingSep->deleteLater();
    }
}

QMenu* RibbonPanel::createPanelMenu(QWidget* parent) const
{
    auto* menu = new QMenu(effectiveCollapsedLabel(), parent ? parent : const_cast<RibbonPanel*>(this));
    menu->setObjectName(QStringLiteral("ModernRibbonPanelMenu:") + _sourceToolbar);
    menu->setAttribute(Qt::WA_NoMouseReplay, true);
    populatePanelMenu(menu);
    return menu;
}

void RibbonPanel::openPanelMenu()
{
    if (_activeMenu && _activeMenu->isVisible()) {
        _activeMenu->close();
        return;
    }

    QMenu* menu = createPanelMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose, true);
    if (menu->actions().isEmpty()) {
        delete menu;
        return;
    }

    _activeMenu = menu;
    connect(menu, &QMenu::aboutToHide, this, [this]() {
        _collapsedButton->update();
        update();
    });

    _collapsedButton->update();

    QWidget* anchor = (_displayMode == RibbonPanelDisplayMode::Collapsed
                       && _collapsedButton->isVisible())
        ? static_cast<QWidget*>(_collapsedButton)
        : static_cast<QWidget*>(this);
    menu->setMinimumWidth(std::max(140, anchor->width()));
    const QPoint globalPos = anchor->mapToGlobal(QPoint(0, anchor->height() + 2));
    menu->popup(globalPos);
}

void RibbonPanel::closePanelMenu()
{
    if (_activeMenu) {
        _activeMenu->close();
    }
}

bool RibbonPanel::isPanelMenuOpen() const
{
    return _activeMenu && _activeMenu->isVisible();
}

void RibbonPanel::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    if (!_showLeadingDivider && !_showTrailingDivider) {
        return;
    }

    QPainter painter(this);
    const RibbonThemeColors theme = RibbonThemeColors::resolve(this);

    painter.setPen(QPen(theme.separatorColor, 1.0));
    if (_showLeadingDivider) {
        painter.drawLine(0, 6, 0, height() - 6);
    }
    if (_showTrailingDivider) {
        const int x = width() - 1;
        painter.drawLine(x, 6, x, height() - 6);
    }
}

void RibbonPanel::resizeEvent(QResizeEvent* event)
{
    QToolBar::resizeEvent(event);
    layoutChildren();
}

void RibbonPanel::actionEvent(QActionEvent* event)
{
    QToolBar::actionEvent(event);
    if (!_populating && !_measuringCache) {
        if (event->type() == QEvent::ActionAdded || event->type() == QEvent::ActionRemoved) {
            invalidateSizeCache();
            layoutChildren();
            updateGeometry();
        }
    }
}

void RibbonPanel::changeEvent(QEvent* event)
{
    if (!_measuringCache) {
        if (event->type() == QEvent::LanguageChange) {
            const QString collapsedText = effectiveCollapsedLabel();
            _collapsedButton->setText(collapsedText);
            _collapsedButton->setAccessibleName(collapsedText);
            _collapsedButton->setToolTip(
                QCoreApplication::translate("Gui::Shell", "Shows %1 commands").arg(collapsedText)
            );
        }
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
            || event->type() == QEvent::PaletteChange || event->type() == QEvent::LanguageChange) {
            invalidateSizeCache();
            layoutChildren();
            updateGeometry();
            update();
        }
    }
    QToolBar::changeEvent(event);
}

}  // namespace Gui
