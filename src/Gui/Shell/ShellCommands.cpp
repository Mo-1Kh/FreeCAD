// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <string>
#include <vector>

#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

#include <App/Application.h>

#include "Application.h"
#include "Command.h"
#include "MainWindow.h"
#include "Shell/ShellCommands.h"
#include "Shell/ShellManager.h"

using namespace Gui;

namespace
{

QString displayShellName(const std::string& shellId)
{
    if (shellId == ShellManager::ClassicShellId) {
        return QCoreApplication::translate("Gui::Shell", QT_TRANSLATE_NOOP("Gui::Shell", "Classic"));
    }
    if (shellId == ShellManager::ModernShellId) {
        return QCoreApplication::translate("Gui::Shell", QT_TRANSLATE_NOOP("Gui::Shell", "Modern"));
    }
    return QString::fromStdString(shellId);
}

QStringList filteredRestartArguments()
{
    QStringList rawArgs = QApplication::arguments();
    if (!rawArgs.isEmpty()) {
        rawArgs.pop_front();
    }

    QStringList cleaned;
    cleaned.reserve(rawArgs.size());
    for (int i = 0; i < rawArgs.size(); ++i) {
        const QString& arg = rawArgs.at(i);
        if (arg == QLatin1String("--ui-shell")) {
            ++i;  // skip option value
            continue;
        }
        if (arg.startsWith(QLatin1String("--ui-shell="))) {
            continue;
        }
        cleaned.append(arg);
    }
    return cleaned;
}

class StdCmdSwitchShell: public Command
{
public:
    StdCmdSwitchShell()
        : Command("Std_SwitchShell")
    {
        sGroup = "View";
        sMenuText = QT_TRANSLATE_NOOP("Gui::Shell", "Switch UI Shell");
        sToolTipText = QT_TRANSLATE_NOOP(
            "Gui::Shell",
            "Selects the user interface shell to use on the next startup"
        );
        sWhatsThis = "Std_SwitchShell";
        sStatusTip = sToolTipText;
        eType = NoTransaction;
    }

    const char* className() const override
    {
        return "Gui::Shell";
    }

protected:
    void activated(int iMsg) override
    {
        Q_UNUSED(iMsg);

        auto* mgr = ShellManager::instance();
        const std::vector<std::string> shells = mgr->availableShells();
        if (shells.empty()) {
            return;
        }

        const std::string activeId = mgr->activeShellId();
        const std::string configuredId = mgr->configuredShellId();

        std::string defaultChoice = configuredId;
        if (defaultChoice == activeId && shells.size() == 2) {
            defaultChoice = (shells[0] == activeId) ? shells[1] : shells[0];
        }

        QDialog dialog(getMainWindow());
        dialog.setMinimumWidth(360);
        dialog.setWindowTitle(
            QCoreApplication::translate("Gui::Shell", QT_TRANSLATE_NOOP("Gui::Shell", "Switch UI Shell"))
        );

        auto* layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(10);

        auto* infoLabel = new QLabel(
            QCoreApplication::translate(
                "Gui::Shell",
                QT_TRANSLATE_NOOP("Gui::Shell", "Current shell: %1. Switching the UI shell takes effect after restarting FreeCAD.")
            )
                .arg(displayShellName(activeId)),
            &dialog
        );
        infoLabel->setWordWrap(true);
        layout->addWidget(infoLabel);

        std::vector<std::pair<std::string, QRadioButton*>> radios;
        radios.reserve(shells.size());
        for (const std::string& id : shells) {
            auto* radio = new QRadioButton(displayShellName(id), &dialog);
            radio->setObjectName(QStringLiteral("ShellOption:") + QString::fromStdString(id));
            if (id == defaultChoice) {
                radio->setChecked(true);
            }
            layout->addWidget(radio);
            radios.emplace_back(id, radio);
        }

        auto* buttonBox = new QDialogButtonBox(&dialog);
        QPushButton* restartNowButton = buttonBox->addButton(
            QCoreApplication::translate("Gui::Shell", QT_TRANSLATE_NOOP("Gui::Shell", "Restart Now")),
            QDialogButtonBox::AcceptRole
        );
        restartNowButton->setDefault(true);
        QPushButton* restartLaterButton = buttonBox->addButton(
            QCoreApplication::translate("Gui::Shell", QT_TRANSLATE_NOOP("Gui::Shell", "Restart Later")),
            QDialogButtonBox::ApplyRole
        );
        buttonBox->addButton(QDialogButtonBox::Cancel);
        layout->addWidget(buttonBox);

        enum class ChoiceResult
        {
            Cancel,
            RestartLater,
            RestartNow,
        };
        ChoiceResult choice = ChoiceResult::Cancel;

        QObject::connect(restartNowButton, &QPushButton::clicked, &dialog, [&]() {
            choice = ChoiceResult::RestartNow;
            dialog.accept();
        });
        QObject::connect(restartLaterButton, &QPushButton::clicked, &dialog, [&]() {
            choice = ChoiceResult::RestartLater;
            dialog.accept();
        });
        QObject::connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

        if (dialog.exec() != QDialog::Accepted || choice == ChoiceResult::Cancel) {
            return;
        }

        std::string selectedShell = defaultChoice;
        for (const auto& [id, radio] : radios) {
            if (radio->isChecked()) {
                selectedShell = id;
                break;
            }
        }

        mgr->setConfiguredShell(selectedShell);

        if (choice == ChoiceResult::RestartNow) {
            constexpr int delayMs = 50;
            QTimer::singleShot(delayMs, []() {
                const QStringList args = filteredRestartArguments();
                if (MainWindow* mw = getMainWindow(); mw && mw->close()) {
                    auto& userParam = App::GetApplication().GetUserParameter();
                    if (userParam.HasSerializer() && !userParam.IgnoreSave()) {
                        userParam.SaveDocument();
                    }
                    QProcess::startDetached(
                        QApplication::applicationFilePath(),
                        args,
                        QApplication::applicationDirPath()
                    );
                }
            });
        }
    }
};

}  // namespace

void Gui::CreateShellCommands()
{
    CommandManager& cmdMgr = Application::Instance->commandManager();
    cmdMgr.addCommand(new StdCmdSwitchShell());
}
