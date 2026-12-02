//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#include "SettingsWindow.h"

#include <QAbstractItemView>
#include <QPainter>
#include <QLabel>
#include <QListWidget>
#include <QStackedWidget>
#include <QStyledItemDelegate>

#include "Motion.h"
#include "Theme.h"
#include "Widget/SegmentedControl.h"
#include <QApplication>
#include <QCheckBox>
#include <QPushButton>
#include <QMessageBox>
#include <QDesktopServices>

#include <Config.h>

using namespace std::chrono_literals;

namespace Gui {

namespace {

class ComboPopupPaintFilter final : public QObject
{
public:
    explicit ComboPopupPaintFilter(QObject *parent) : QObject{parent} {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) {
            auto *popup = qobject_cast<QWidget *>(watched);
            const auto &colors = Theme::Manager::Instance().Colors();
            QPainter painter{popup};
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.fillRect(popup->rect(), Qt::transparent);
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(colors.popupBorder);
            painter.setBrush(colors.popupSurface);
            painter.drawRoundedRect(QRectF{popup->rect()}.adjusted(3, 3, -3, -3), 8, 8);
            // Consume the private QFrame paint event to avoid a second, native rectangular border.
            return true;
        }
        return QObject::eventFilter(watched, event);
    }
};

// The selection of the navigation pane as one pill that flows from item to item the way the
// popup's noise control does, instead of jumping.
class NavHighlight final : public QObject
{
public:
    explicit NavHighlight(QListWidget *list) : QObject{list}, _list{list}
    {
        list->viewport()->installEventFilter(this);
        _slide.setDuration(Widget::SegmentedControl::kSlideDuration);
        _slide.setStartValue(0.0);
        _slide.setEndValue(1.0);
        connect(&_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            _progress = v.toReal();
            _list->viewport()->update();
        });
        connect(list, &QListWidget::currentRowChanged, this, &NavHighlight::MoveTo);
        MoveTo(list->currentRow());
    }

private:
    QListWidget *_list;
    int _row{-1};
    QRectF _from;
    qreal _progress{1.0};
    QVariantAnimation _slide;

    // The item's painted background, inside the vertical margins the stylesheet gives it.
    QRectF ItemRect(int row) const
    {
        auto *item = _list->item(row);
        return item == nullptr ? QRectF{}
                               : QRectF{_list->visualItemRect(item)}.adjusted(0, 2, 0, -2);
    }

    static QRectF Transposed(const QRectF &rect)
    {
        return {rect.y(), rect.x(), rect.height(), rect.width()};
    }

    QRectF Current() const
    {
        const QRectF to = ItemRect(_row);
        if (_progress >= 1.0 || _from.isNull()) {
            return to;
        }
        // The droplet runs vertically here: compute it on the transposed rectangles.
        auto rect = Transposed(
            Widget::SegmentedControl::DropletRect(Transposed(_from), Transposed(to), _progress));
        // Its squash scales with the item's width, far wider than the popup's pills are tall;
        // keep the narrowing to a hint.
        constexpr qreal kMaxNarrowing = 8;
        if (rect.width() < to.width() - kMaxNarrowing) {
            const qreal center = rect.center().x();
            const qreal half = (to.width() - kMaxNarrowing) / 2;
            rect.setLeft(center - half);
            rect.setRight(center + half);
        }
        return rect;
    }

    void MoveTo(int row)
    {
        if (row == _row) {
            return;
        }
        const bool animate = _row >= 0 && _list->isVisible() && Motion::Enabled();
        _from = animate ? Current() : QRectF{};
        _row = row;
        _slide.stop();
        _progress = 1.0;
        if (animate) {
            _progress = 0.0;
            _slide.start();
        }
        _list->viewport()->update();
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Paint && _row >= 0) {
            // Drawn before the items, which paint their selected state transparent over it.
            QPainter painter{_list->viewport()};
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(Theme::Manager::Instance().Colors().accent);
            painter.drawRoundedRect(Current(), 7, 7);
        }
        return QObject::eventFilter(watched, event);
    }
};

// Bound earbuds as two lines: the name, and a coloured dot with where they stand.
class DeviceItemDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static constexpr int kStatusRole = Qt::UserRole + 1;
    static constexpr int kKindRole = Qt::UserRole + 2;
    enum Kind { Showing, Connected, NotConnected };

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index)
        const override
    {
        const auto status = index.data(kStatusRole).toString();
        if (status.isEmpty()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        QStyleOptionViewItem opt{option};
        initStyleOption(&opt, index);
        const QString name = opt.text;
        opt.text.clear();
        const QWidget *widget = opt.widget;
        auto *style = widget != nullptr ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

        const auto &colors = Theme::Manager::Instance().Colors();
        const QRectF area = QRectF{opt.rect}.adjusted(12, 6, -12, -6);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);

        QFont nameFont = opt.font;
        nameFont.setWeight(QFont::DemiBold);
        const QFontMetricsF nameMetrics{nameFont};
        painter->setFont(nameFont);
        painter->setPen(colors.text);
        const QRectF nameRect{area.left(), area.top(), area.width(), nameMetrics.height()};
        painter->drawText(
            nameRect, Qt::AlignLeft | Qt::AlignVCenter,
            nameMetrics.elidedText(name, Qt::ElideRight, nameRect.width()));

        QFont statusFont = opt.font;
        statusFont.setPointSizeF(opt.font.pointSizeF() * 0.92);
        const QFontMetricsF statusMetrics{statusFont};
        const QRectF statusRect{
            area.left(), area.bottom() - statusMetrics.height(), area.width(),
            statusMetrics.height()};

        QColor dot;
        switch (index.data(kKindRole).toInt()) {
        case Showing:
            dot = colors.accent;
            break;
        case Connected:
            dot = colors.batteryNormal;
            break;
        default:
            dot = colors.textDisabled;
            break;
        }
        constexpr qreal kDot = 7;
        painter->setPen(Qt::NoPen);
        painter->setBrush(dot);
        painter->drawEllipse(
            QPointF{statusRect.left() + kDot / 2, statusRect.center().y()}, kDot / 2, kDot / 2);

        painter->setFont(statusFont);
        painter->setPen(colors.textSecondary);
        painter->drawText(
            statusRect.adjusted(kDot + 6, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, status);
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        auto size = QStyledItemDelegate::sizeHint(option, index);
        if (!index.data(kStatusRole).toString().isEmpty()) {
            size.setHeight((std::max)(size.height(), 50));
        }
        return size;
    }
};

void ConfigureComboBoxPopup(QComboBox *comboBox)
{
    auto *view = comboBox->view();
    view->setFrameShape(QFrame::NoFrame);

    // Qt wraps combo views in a private QFrame. Paint one antialiased surface on a translucent
    // window; a QRegion mask would discard the partially transparent pixels along its corners.
    auto *popup = view->window();
    popup->setObjectName("apdComboPopup");
    Theme::ConfigurePopupSurface(popup);
    popup->installEventFilter(new ComboPopupPaintFilter{popup});
    view->viewport()->setAutoFillBackground(false);
}

} // namespace

SettingsWindow::SettingsWindow(
    std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect,
    QWidget *parent)
    : QDialog{parent}, _getCurrentLocaleIndex{std::move(getCurrentLocaleIndex)},
      _quickConnect{quickConnect}
{
    _ui.setupUi(this);

    // Navigation pane + stacked pages replace the former tab widget.
    APD_ASSERT(_ui.navList->count() == _ui.pages->count());

    _pageFade = new Widget::SnapshotFade{_ui.pages->parentWidget()};
    _pageRise = new QPropertyAnimation{this};
    _pageRise->setPropertyName("pos");
    _pageRise->setDuration(Motion::kGentle);
    _pageRise->setEasingCurve(Motion::Enter());
    connect(_ui.navList, &QListWidget::currentRowChanged, this, &SettingsWindow::ShowPage);
    _ui.navList->setCurrentRow(0);
    _ui.pagesScrollArea->viewport()->installEventFilter(this);
    // A page whose content changes height (wrapping, a new font) asks for a refit.
    for (int i = 0; i < _ui.pages->count(); ++i) {
        _ui.pages->widget(i)->installEventFilter(this);
    }
    _ui.pagesScrollAreaContents->installEventFilter(this);

    _themeFade = new Widget::SnapshotFade{this};
    connect(&Theme::Manager::Instance(), &Theme::Manager::AboutToChange, this, [this] {
        _themeSnapshot = isVisible() && Motion::Enabled() ? grab() : QPixmap{};
    });
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, [this] {
        if (!_themeSnapshot.isNull()) {
            _themeFade->Play(_themeSnapshot, rect(), Motion::kGentle);
            _themeSnapshot = {};
        }
    });
    // A page shorter than the window starts at the top rather than floating in the middle.
    _ui.pagesScrollLayout->setAlignment(_ui.pages, Qt::AlignTop);
    FitPagesToCurrent();
    new NavHighlight{_ui.navList};

    for (const auto &[label, checkBox] :
         {
             std::pair{_ui.lbLowAudioLatency, _ui.cbLowAudioLatency},
             std::pair{_ui.lbAutoEarDetection, _ui.cbAutoEarDetection},
             std::pair{_ui.lbLidPopup, _ui.cbLidPopup},
             std::pair{_ui.lbLowBatteryAlert, _ui.cbLowBatteryAlert},
             std::pair{_ui.lbTrayQuickConnect, _ui.cbTrayQuickConnectEnabled},
             std::pair{_ui.lbAudioAutoConnect, _ui.cbAudioAutoConnectEnabled},
         })
    {
        label->setBuddy(checkBox);
        checkBox->setAccessibleName(label->text());
    }

    // The default combo popup delegate ignores stylesheet item padding; the styled one honours it.
    _ui.cbLanguages->setItemDelegate(new QStyledItemDelegate{_ui.cbLanguages});
    _ui.cbAppearanceMode->setItemDelegate(new QStyledItemDelegate{_ui.cbAppearanceMode});
    _ui.cbTrayQuickConnectDevice->setItemDelegate(
        new QStyledItemDelegate{_ui.cbTrayQuickConnectDevice});
    ConfigureComboBoxPopup(_ui.cbLanguages);
    ConfigureComboBoxPopup(_ui.cbAppearanceMode);
    ConfigureComboBoxPopup(_ui.cbTrayQuickConnectDevice);
    _ui.lbAppearance->setBuddy(_ui.cbAppearanceMode);
    _ui.cbAppearanceMode->setAccessibleName(_ui.lbAppearance->text());

    // Neither is the dialog's default action; without this the first one would be drawn as the
    // accent-coloured default button.
    _ui.pbUnbind->setAutoDefault(false);
    _ui.pbAddDevice->setAutoDefault(false);
    _ui.lwDevices->setSelectionMode(QAbstractItemView::SingleSelection);
    _ui.lwDevices->setItemDelegate(new DeviceItemDelegate{_ui.lwDevices});
    _ui.lwDevices->setFocusPolicy(Qt::NoFocus);
    // The colour of the selected earbuds, which the popup draws them in.
    _lbDeviceColor = new QLabel{tr("Color"), _ui.cardDevice};
    _cbDeviceColor = new QComboBox{_ui.cardDevice};
    _cbDeviceColor->setItemDelegate(new QStyledItemDelegate{_cbDeviceColor});
    ConfigureComboBoxPopup(_cbDeviceColor);
    for (const auto color :
         {Core::Buds::DeviceColor::White, Core::Buds::DeviceColor::Black,
          Core::Buds::DeviceColor::SkyBlue})
    {
        _cbDeviceColor->addItem(DeviceColorName(color), static_cast<int>(color));
    }
    _lbDeviceColor->setBuddy(_cbDeviceColor);
    _cbDeviceColor->setAccessibleName(_lbDeviceColor->text());
    _ui.cardDeviceButtons->insertWidget(0, _lbDeviceColor);
    _ui.cardDeviceButtons->insertWidget(1, _cbDeviceColor);

    connect(_ui.lwDevices, &QListWidget::itemSelectionChanged, this, [this] {
        const auto selected = SelectedDeviceAddress();
        _ui.pbUnbind->setEnabled(selected.has_value());
        _cbDeviceColor->setEnabled(selected.has_value());
        _lbDeviceColor->setEnabled(selected.has_value());
        if (selected.has_value()) {
            const QSignalBlocker blocker{_cbDeviceColor};
            const auto color = Core::Buds::ColorOf(GetCurrent().device_colors, *selected);
            _cbDeviceColor->setCurrentIndex(_cbDeviceColor->findData(static_cast<int>(color)));
        }
    });
    connect(_cbDeviceColor, &QComboBox::currentIndexChanged, this, [this](int index) {
        const auto selected = SelectedDeviceAddress();
        if (!selected.has_value() || index < 0) {
            return;
        }
        const auto color =
            static_cast<Core::Buds::DeviceColor>(_cbDeviceColor->itemData(index).toInt());
        auto settings = ModifiableAccess();
        settings->device_colors = Core::Buds::WithColor(settings->device_colors, *selected, color);
    });
    connect(_ui.pbAddDevice, &QPushButton::clicked, this, [this] { _binder->AddDevice(); });
    UpdateDevices({});
    _ui.pbOpenLogsDirectory->setAutoDefault(false);
    for (auto *button : _ui.buttonBox->buttons()) {
        if (auto *pushButton = qobject_cast<QPushButton *>(button); pushButton != nullptr) {
            pushButton->setAutoDefault(false);
        }
    }

    _aboutTextTemplate = _ui.label->text();
    UpdateDescriptions();
    UpdateStandardButtonTexts();
    connect(
        &Theme::Manager::Instance(), &Theme::Manager::Changed, this,
        &SettingsWindow::UpdateDescriptions);

    InitCreditsText();

    auto versionText =
        QString{"<a href=\"%1\">v%2</a>"}.arg(Config::UrlCurrentRelease).arg(CONFIG_VERSION_STRING);
#if defined APD_BUILD_GIT_HASH
    versionText +=
        QString{" (<a href=\"%1\">%2</a>)"}
            .arg(QString{"%1/commit/%2"}.arg(Config::UrlRepository).arg(APD_BUILD_GIT_HASH))
            .arg(QString{APD_BUILD_GIT_HASH}.left(7));
#endif
    _ui.lbVersion->setText(versionText);

    for (const auto &locale : Utils::AvailableLocales()) {
        const auto displayName = locale.language() == QLocale::English
                                     ? QStringLiteral("English")
                                     : locale.nativeLanguageName();
        _ui.cbLanguages->addItem(displayName);
    }
    _ui.cbLanguages->addItem("...");

    connect(&_quickConnect, &Core::QuickConnect::Controller::DevicesChanged, this, [this] {
        UpdateQuickConnectDevices(GetCurrent());
    });

    Update(GetCurrent(), false);

    connect(
        _ui.buttonBox->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this,
        &SettingsWindow::RestoreDefaults);

    connect(
        _ui.cbLanguages, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
            if (_trigger) {
                On_cbLanguages_currentIndexChanged(index);
            }
        });

    connect(_ui.cbAutoRun, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbAutoRun_toggled(checked);
        }
    });

    connect(
        _ui.cbAppearanceMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (_trigger) {
                On_cbAppearanceMode_currentIndexChanged(index);
            }
        });

    connect(_ui.cbTrayQuickConnectEnabled, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbTrayQuickConnectEnabled_toggled(checked);
        }
    });
    connect(_ui.cbAudioAutoConnectEnabled, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            ModifiableAccess()->audio_auto_connect_enabled = checked;
        }
    });

    connect(
        _ui.cbTrayQuickConnectDevice, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (_trigger) {
                On_cbTrayQuickConnectDevice_currentIndexChanged(index);
            }
        });

    connect(_ui.cbLowAudioLatency, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbLowAudioLatency_toggled(checked);
        }
    });

    connect(_ui.cbAutoEarDetection, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbAutoEarDetection_toggled(checked);
        }
    });

    connect(_ui.cbLowBatteryAlert, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            ModifiableAccess()->low_battery_alert = checked;
        }
    });

    connect(_ui.cbLidPopup, &QCheckBox::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbLidPopup_toggled(checked);
        }
    });

    connect(
        _ui.rbDisplayBatteryOnTrayIconDisable, &QRadioButton::toggled, this, [this](bool checked) {
            if (_trigger) {
                On_cbDisplayBatteryOnTrayIcon_toggled(TrayIconBatteryBehavior::Disable);
            }
        });

    connect(
        _ui.rbDisplayBatteryOnTrayIconWhenLowBattery, &QRadioButton::toggled, this,
        [this](bool checked) {
            if (_trigger) {
                On_cbDisplayBatteryOnTrayIcon_toggled(TrayIconBatteryBehavior::WhenLowBattery);
            }
        });

    connect(
        _ui.rbDisplayBatteryOnTrayIconAlways, &QRadioButton::toggled, this, [this](bool checked) {
            if (_trigger) {
                On_cbDisplayBatteryOnTrayIcon_toggled(TrayIconBatteryBehavior::Always);
            }
        });

    connect(
        _ui.rbDisplayBatteryOnTaskbarDisable, &QRadioButton::toggled, this, [this](bool checked) {
            if (_trigger) {
                On_cbDisplayBatteryOnTaskbar_toggled(TaskbarStatusBehavior::Disable);
            }
        });

    connect(_ui.rbDisplayBatteryOnTaskbarText, &QRadioButton::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbDisplayBatteryOnTaskbar_toggled(TaskbarStatusBehavior::Text);
        }
    });

    connect(_ui.rbDisplayBatteryOnTaskbarIcon, &QRadioButton::toggled, this, [this](bool checked) {
        if (_trigger) {
            On_cbDisplayBatteryOnTaskbar_toggled(TaskbarStatusBehavior::Icon);
        }
    });

    connect(_ui.pbUnbind, &QPushButton::clicked, this, [this]() {
        if (_trigger) {
            On_pbUnbind_clicked();
        }
    });

    connect(_ui.pbOpenLogsDirectory, &QPushButton::clicked, this, [this]() {
        if (_trigger) {
            On_pbOpenLogsDirectory_clicked();
        }
    });
}

void SettingsWindow::ShowPage(int index)
{
    if (index < 0 || index == _ui.pages->currentIndex()) {
        return;
    }
    const bool animate = isVisible() && Motion::Enabled();
    const QPixmap before = animate ? _ui.pages->grab() : QPixmap{};
    _pageRise->stop();
    _ui.pages->setCurrentIndex(index);
    FitPagesToCurrent();
    if (!animate) {
        return;
    }

    // The old page lifts away as it fades; the new one rises from just below.
    _pageFade->Play(
        before, QRect{_ui.pages->pos(), before.deviceIndependentSize().toSize()}, Motion::kBase,
        QPoint{0, -8});
    auto *page = _ui.pages->currentWidget();
    const QPoint rest = page->pos();
    _pageRise->setTargetObject(page);
    _pageRise->setStartValue(rest + QPoint{0, 12});
    _pageRise->setEndValue(rest);
    _pageRise->start();
}

bool SettingsWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == _ui.pagesScrollArea->viewport() && event->type() == QEvent::Resize) {
        FitPagesToCurrent();
    }
    else if (
        event->type() == QEvent::LayoutRequest &&
        (watched == _ui.pages->currentWidget() || watched == _ui.pagesScrollAreaContents))
    {
        ScheduleFit();
    }
    return QDialog::eventFilter(watched, event);
}

void SettingsWindow::ScheduleFit()
{
    if (std::exchange(_fitScheduled, true)) {
        return;
    }
    QTimer::singleShot(0, this, [this] {
        _fitScheduled = false;
        FitPagesToCurrent();
    });
}

void SettingsWindow::FitPagesToCurrent()
{
    // A stacked widget is as tall as its tallest page; let only the current one count, so a short
    // page needs no scroll bar.
    auto *page = _ui.pages->currentWidget();
    if (page == nullptr) {
        return;
    }
    // Wrapped descriptions make the height depend on the width they are laid out at: the
    // viewport's, less the margins beside the pages.
    const auto margins = _ui.pagesScrollLayout->contentsMargins();
    const int width = _ui.pagesScrollArea->viewport()->width() - margins.left() - margins.right();
    const int forWidth = page->hasHeightForWidth() ? page->heightForWidth(width) : -1;
    _ui.pages->setFixedHeight(forWidth > 0 ? forWidth : page->sizeHint().height());
}

int SettingsWindow::GetTabCount() const
{
    return _ui.pages->count();
}

void SettingsWindow::SetLowAudioLatencyChecked(bool checked)
{
    const auto oldTrigger = _trigger;
    _trigger = false;
    _ui.cbLowAudioLatency->setChecked(checked);
    _trigger = oldTrigger;
}

int SettingsWindow::GetTabCurrentIndex() const
{
    return _ui.pages->currentIndex();
}

int SettingsWindow::GetTabLastVisibleIndex() const
{
    return GetTabCount() - 1;
}

void SettingsWindow::SetTabIndex(int index)
{
    _ui.navList->setCurrentRow(index);
}

void SettingsWindow::UpdateDescriptions()
{
    // The setting descriptions live in `Core::Settings` (as `Impl::Desc`) and are translated
    // there, so they are re-read on every language change.
    const auto &constMetaFields = GetConstMetaFields();

    _ui.lbDescLowAudioLatency->setText(constMetaFields.low_audio_latency.Description());
    _ui.lbDescAutoEarDetection->setText(constMetaFields.automatic_ear_detection.Description());
    _ui.lbDescLidPopup->setText(constMetaFields.popup_on_connect.Description());
    _ui.lbDescLowBatteryAlert->setText(constMetaFields.low_battery_alert.Description());
    _ui.lbDescTrayQuickConnect->setText(constMetaFields.tray_quick_connect_enabled.Description());
    _ui.lbDescAudioAutoConnect->setText(constMetaFields.audio_auto_connect_enabled.Description());

    // The About text carries a hard-coded link colour inside the (translated) HTML; swap it
    // for the theme accent so it stays readable in dark mode.
    const auto accent = Theme::Manager::Instance().Accent().name(QColor::HexRgb);
    _ui.label->setText(QString{_aboutTextTemplate}.replace("#0000ff", accent, Qt::CaseInsensitive));
}

void SettingsWindow::UpdateStandardButtonTexts()
{
    _ui.buttonBox->button(QDialogButtonBox::RestoreDefaults)->setText(tr("Restore Defaults"));
    _ui.buttonBox->button(QDialogButtonBox::Close)->setText(tr("Close"));
}

void SettingsWindow::InitCreditsText()
{
    //: To credit translators, you can leave your name here if you wish.
    //: (Sorted by time added, separated by "|" character, only single "|" for empty)
    auto l10nContributorsStr = tr("|");
    if (!l10nContributorsStr.isEmpty()) {
        auto l10nContributors = l10nContributorsStr.split('|', Qt::SkipEmptyParts);
        if (l10nContributors.isEmpty()) {
            l10nContributorsStr.clear();
        }
        else {
            l10nContributorsStr = tr("Translation Contributors:");
            for (const auto &contributor : l10nContributors) {
                l10nContributorsStr += "<br> - " + contributor.trimmed();
            }
            l10nContributorsStr += "<br><br>";
        }
    }

    static QString libs = [] {
        struct LibInfo {
            const char *name, *url, *license, *licenseUrl;
        };
        static std::vector<LibInfo> libs{
            // clang-format off
            { "Qt 6", "https://www.qt.io/download-qt-installer", "LGPLv3", "https://doc.qt.io/qt-6/lgpl.html" },
            { "spdlog", "https://github.com/gabime/spdlog", "MIT", "https://github.com/gabime/spdlog/blob/v1.x/LICENSE" },
            { "cxxopts", "https://github.com/jarro2783/cxxopts", "MIT", "https://github.com/jarro2783/cxxopts/blob/master/LICENSE" },
            { "SingleApplication", "https://github.com/itay-grudev/SingleApplication", "MIT", "https://github.com/itay-grudev/SingleApplication/blob/master/LICENSE" },
            { "pfr", "https://github.com/boostorg/pfr", "BSL-1.0", "https://github.com/boostorg/pfr/blob/develop/LICENSE_1_0.txt" },
            { "magic_enum", "https://github.com/Neargye/magic_enum", "MIT", "https://github.com/Neargye/magic_enum/blob/master/LICENSE" },
            { "stacktrace", "https://github.com/boostorg/stacktrace", "BSL-1.0", "https://www.boost.org/LICENSE_1_0.txt" } // clang-format on
        };

        QString result;
        for (const auto &lib : libs) {
            result += QString{"<br> - <a href=\"%2\">%1</a> (<a href=\"%4\">%3 License</a>)"}
                          .arg(lib.name)
                          .arg(lib.url)
                          .arg(lib.license)
                          .arg(lib.licenseUrl);
        }
        return result;
    }();
    auto libsStr = tr("Third-Party Libraries:") + libs;

    _ui.tbCredits->setHtml(l10nContributorsStr + libsStr);
}

void SettingsWindow::RestoreDefaults()
{
    Save(GetDefault());
    Update(GetCurrent(), false);
}

void SettingsWindow::Update(const Fields &fields, bool trigger)
{
    _trigger = trigger;

    auto currentLangIndex = _getCurrentLocaleIndex();
    _lastLanguageIndex = currentLangIndex;
    _ui.cbLanguages->setCurrentIndex(currentLangIndex);

    _ui.cbAutoRun->setChecked(fields.auto_run);

    _ui.cbAppearanceMode->setCurrentIndex(static_cast<int>(fields.appearance_mode));

    _ui.cbLowAudioLatency->setChecked(fields.low_audio_latency);

    _ui.cbAutoEarDetection->setChecked(fields.automatic_ear_detection);
    _ui.cbLidPopup->setChecked(fields.popup_on_connect);

    auto [batteryOnTrayIconDisable, batteryOnTrayIconWhenLowBattery, batteryOnTrayIconAlways] =
        std::make_tuple(
            fields.tray_icon_battery == TrayIconBatteryBehavior::Disable,
            fields.tray_icon_battery == TrayIconBatteryBehavior::WhenLowBattery,
            fields.tray_icon_battery == TrayIconBatteryBehavior::Always);

    _ui.rbDisplayBatteryOnTrayIconDisable->setChecked(batteryOnTrayIconDisable);
    _ui.rbDisplayBatteryOnTrayIconWhenLowBattery->setChecked(batteryOnTrayIconWhenLowBattery);
    _ui.rbDisplayBatteryOnTrayIconAlways->setChecked(batteryOnTrayIconAlways);

    auto [batteryOnTaskbarDisable, batteryOnTaskbarText, batteryOnTaskbarIcon] = std::make_tuple(
        fields.battery_on_taskbar == TaskbarStatusBehavior::Disable,
        fields.battery_on_taskbar == TaskbarStatusBehavior::Text,
        fields.battery_on_taskbar == TaskbarStatusBehavior::Icon);

    _ui.rbDisplayBatteryOnTaskbarDisable->setChecked(batteryOnTaskbarDisable);
    _ui.rbDisplayBatteryOnTaskbarText->setChecked(batteryOnTaskbarText);
    _ui.rbDisplayBatteryOnTaskbarIcon->setChecked(batteryOnTaskbarIcon);

    _ui.cbLowBatteryAlert->setChecked(fields.low_battery_alert);

    UpdateQuickConnectDevices(fields);

    _trigger = true;
}

void SettingsWindow::UpdateQuickConnectDevices(const Fields &fields)
{
    const auto previousTrigger = _trigger;
    _trigger = false;

    const auto &selectedId = fields.tray_quick_connect_device_id;

    _ui.cbTrayQuickConnectDevice->clear();
    for (const auto &device : _quickConnect.Devices()) {
        _ui.cbTrayQuickConnectDevice->addItem(device.name, device.id);
    }

    auto selectedIndex = _ui.cbTrayQuickConnectDevice->findData(selectedId);
    if (selectedIndex == -1 && !selectedId.isEmpty()) {
        // The saved device is paired but not reporting an audio endpoint right now - switched off,
        // out of range, or the enumeration has not finished. Show it as chosen but unavailable
        // rather than an empty box that reads like nothing was ever configured.
        _ui.cbTrayQuickConnectDevice->addItem(tr("Saved device (not available)"), selectedId);
        selectedIndex = _ui.cbTrayQuickConnectDevice->count() - 1;
    }
    _ui.cbTrayQuickConnectDevice->setCurrentIndex(selectedIndex);

    _ui.cbTrayQuickConnectEnabled->setChecked(fields.tray_quick_connect_enabled);
    _ui.cbAudioAutoConnectEnabled->setChecked(fields.audio_auto_connect_enabled);
    // Always leave the checkbox usable: a transient empty enumeration must never trap the user in
    // a state they cannot turn off.
    _ui.cbTrayQuickConnectEnabled->setEnabled(true);
    _ui.cbTrayQuickConnectDevice->setEnabled(_ui.cbTrayQuickConnectDevice->count() > 0);

    _trigger = previousTrigger;
}

void SettingsWindow::showEvent(QShowEvent *event)
{
    Update(GetCurrent(), false);

    // Enumerating paired Bluetooth devices and every audio endpoint is not free, so it happens
    // when the dialog is opened rather than on every application start.
    _quickConnect.RefreshDevices();
}

void SettingsWindow::On_cbLanguages_currentIndexChanged(int index)
{
    if (_ui.cbLanguages->count() != index + 1) {
        _lastLanguageIndex = index;

        const auto &availableLocales = Utils::AvailableLocales();
        const auto &locale = availableLocales.at(index);

        ModifiableAccess()->language_locale = locale.name();
    }
    else {
        _ui.cbLanguages->setCurrentIndex(_lastLanguageIndex);
        QDesktopServices::openUrl(
            QUrl{QString{Config::UrlRepository} + "/blob/main/CONTRIBUTING.md#-translation-guide"});
    }
}

void SettingsWindow::On_cbAutoRun_toggled(bool checked)
{
    ModifiableAccess()->auto_run = checked;
}

void SettingsWindow::On_cbTrayQuickConnectEnabled_toggled(bool checked)
{
    ModifiableAccess()->tray_quick_connect_enabled = checked;
}

void SettingsWindow::On_cbTrayQuickConnectDevice_currentIndexChanged(int index)
{
    const auto id = _ui.cbTrayQuickConnectDevice->itemData(index).toString();
    ModifiableAccess()->tray_quick_connect_device_id = id;
}

std::optional<uint64_t> SettingsWindow::SelectedDeviceAddress() const
{
    const auto selected = _ui.lwDevices->selectedItems();
    if (selected.isEmpty() || !selected.front()->data(Qt::UserRole).isValid()) {
        return std::nullopt;
    }
    return selected.front()->data(Qt::UserRole).toULongLong();
}

QString SettingsWindow::DeviceColorName(Core::Buds::DeviceColor color)
{
    switch (color) {
    case Core::Buds::DeviceColor::Black:
        return tr("Black");
    case Core::Buds::DeviceColor::SkyBlue:
        return tr("Sky blue");
    default:
        return tr("White");
    }
}

void SettingsWindow::On_pbUnbind_clicked()
{
    const auto address = SelectedDeviceAddress();
    if (!address.has_value()) {
        return;
    }
    _ui.pbUnbind->setDisabled(true);
    DeviceBinder::Remove(*address);
}

void SettingsWindow::UpdateDevices(const QList<Core::Buds::DeviceSummary> &devices)
{
    _devices = devices;
    _ui.lwDevices->clear();
    for (const auto &device : devices) {
        const auto name = device.name.isEmpty() ? tr("Unknown earbuds") : device.name;
        const auto status = device.active      ? tr("Showing")
                            : device.connected ? tr("Connected")
                                               : tr("Not connected");
        // An escape, not the literal dot: the source has been mis-decoded as GBK before.
        auto *item = new QListWidgetItem{name, _ui.lwDevices};
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(device.address));
        item->setData(DeviceItemDelegate::kStatusRole, status);
        item->setData(
            DeviceItemDelegate::kKindRole, device.active      ? DeviceItemDelegate::Showing
                                           : device.connected ? DeviceItemDelegate::Connected
                                                              : DeviceItemDelegate::NotConnected);
        // An escape, not the literal dot: the source has been mis-decoded as GBK before.
        item->setData(Qt::AccessibleTextRole, QStringLiteral(u"%1 \u00B7 %2").arg(name, status));
    }
    if (devices.isEmpty()) {
        auto *item = new QListWidgetItem{tr("No earbuds bound yet"), _ui.lwDevices};
        item->setFlags(Qt::NoItemFlags);
    }
    _ui.pbUnbind->setEnabled(false);
    _cbDeviceColor->setEnabled(false);
    _lbDeviceColor->setEnabled(false);
    // With one pair there is nothing to choose: select it so its colour can be set right away.
    if (devices.size() == 1) {
        _ui.lwDevices->setCurrentRow(0);
    }
}

void SettingsWindow::On_cbDisplayBatteryOnTrayIcon_toggled(TrayIconBatteryBehavior behavior)
{
    ModifiableAccess()->tray_icon_battery = behavior;
}

void SettingsWindow::On_cbAppearanceMode_currentIndexChanged(int index)
{
    if (index < static_cast<int>(AppearanceMode::System) ||
        index > static_cast<int>(AppearanceMode::Dark))
    {
        return;
    }
    ModifiableAccess()->appearance_mode = static_cast<AppearanceMode>(index);
}

void SettingsWindow::On_cbDisplayBatteryOnTaskbar_toggled(TaskbarStatusBehavior behavior)
{
    ModifiableAccess()->battery_on_taskbar = behavior;
}

void SettingsWindow::On_cbLowAudioLatency_toggled(bool checked)
{
    ModifiableAccess()->low_audio_latency = checked;
}

void SettingsWindow::On_cbAutoEarDetection_toggled(bool checked)
{
    ModifiableAccess()->automatic_ear_detection = checked;
}

void SettingsWindow::On_cbLidPopup_toggled(bool checked)
{
    ModifiableAccess()->popup_on_connect = checked;
}

void SettingsWindow::On_pbOpenLogsDirectory_clicked()
{
    Utils::File::OpenFileLocation(Logger::GetLogFilePath());
}

} // namespace Gui
