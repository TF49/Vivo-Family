//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "TrayPanel.h"

#include <algorithm>
#include <tuple>

#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QScreen>
#include <QTimer>

#include "Theme.h"
#include "Utils.h"
#include "Widget/PanelRow.h"
#include "Widget/SegmentedControl.h"
#include "Widget/ToggleSwitch.h"

namespace Gui {

namespace {

constexpr int kRadius = 14;
constexpr int kScreenMargin = 8;
// Where the text of the rows begins, for the section titles to line up with it.
constexpr int kTextLeft = 16;
constexpr int kChoiceIndent = 38;

// A hairline between the sections.
class Separator : public QWidget
{
public:
    explicit Separator(QWidget *parent) : QWidget{parent}
    {
        setFixedHeight(11);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter{this};
        QColor line = Theme::Manager::Instance().Colors().mainTextSecondary;
        line.setAlphaF(0.22);
        painter.setPen(QPen{line, 1.0});
        const qreal y = height() / 2.0;
        painter.drawLine(QPointF{static_cast<qreal>(kTextLeft), y}, QPointF{static_cast<qreal>(width() - kTextLeft), y});
    }
};

} // namespace

TrayPanel::TrayPanel(QWidget *parent)
    : QWidget{parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint}
{
    setAttribute(Qt::WA_TranslucentBackground);
    setProperty(Theme::Manager::kSkipDwmProperty, true);
    setFixedWidth(kWidth);

    _layout = new QVBoxLayout{this};
    _layout->setContentsMargins(0, 8, 0, 8);
    _layout->setSpacing(0);

    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, [this] { Rebuild(); });
    Rebuild();
}

void TrayPanel::SetPresentation(const TrayPanelPresentation &presentation)
{
    if (presentation == _presentation) {
        return;
    }
    _presentation = presentation;
    Rebuild();
}

void TrayPanel::Popup(const QPoint &anchor)
{
    _phoneExpanded = false;
    Rebuild();

    auto *screen = QGuiApplication::screenAt(anchor);
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect area = screen->availableGeometry();
    const int x = std::clamp(
        anchor.x() - width() / 2, area.left() + kScreenMargin,
        area.right() + 1 - width() - kScreenMargin);
    // Above the click, the way menus open from the taskbar; below it with no room above.
    int y = (std::min)(anchor.y(), area.bottom() + 1) - height() - kScreenMargin;
    _bottom = y + height();
    if (y < area.top() + kScreenMargin) {
        y = (std::max)(anchor.y(), area.top()) + kScreenMargin;
        _bottom.reset();
    }
    move(x, y);
    show();
    raise();
    activateWindow();
}

void TrayPanel::Rebuild()
{
    // Rows go on the next turn of the event loop: one of them may be what was just clicked. Their
    // names go now, so that a lookup by name finds only the rows on show.
    while (auto *item = _layout->takeAt(0)) {
        if (auto *widget = item->widget()) {
            widget->hide();
            widget->setObjectName({});
            for (auto *child : widget->findChildren<QObject *>()) {
                child->setObjectName({});
            }
            widget->deleteLater();
        }
        delete item;
    }
    _noiseControl.clear();

    const auto &colors = Theme::Manager::Instance().Colors();
    const auto &presentation = _presentation;

    // Earbuds
    AddSectionTitle(tr("Earbuds"));
    for (const auto &earbuds : presentation.earbuds) {
        auto *row = AddRow(QString{"earbuds:%1"}.arg(earbuds.address));
        row->SetGlyph(Widget::PanelRow::Glyph::Earbuds);
        row->SetLit(earbuds.connected);
        row->SetTitle(earbuds.name);
        row->SetDetail(earbuds.detail);
        row->SetCheckMark(earbuds.active);
        row->setEnabled(earbuds.connected);
        connect(row, &QAbstractButton::clicked, this, [this, address = earbuds.address] {
            CloseThen([this, address] { emit SwitchDeviceRequested(address); });
        });
    }
    auto *add = AddRow("addEarbuds");
    add->SetGlyph(Widget::PanelRow::Glyph::Add);
    add->SetTitle(tr("Add earbuds..."));
    connect(add, &QAbstractButton::clicked, this, [this] {
        CloseThen([this] { emit AddDeviceRequested(); });
    });

    if (presentation.noiseMode.has_value()) {
        auto *noise = new QWidget{this};
        noise->setObjectName("noise");
        auto *box = new QVBoxLayout{noise};
        box->setContentsMargins(kTextLeft, 6, kTextLeft, 8);
        box->setSpacing(6);

        auto *title = new QLabel{
            presentation.noiseEnabled ? tr("Noise control")
                                      : tr("Wear an earbud to switch noise control"),
            noise};
        auto font = title->font();
        font.setPointSizeF(8.5);
        title->setFont(font);
        Utils::Qt::SetPaletteColor(title, QPalette::WindowText, colors.mainTextSecondary);

        auto *control = new Widget::SegmentedControl{noise};
        control->setFixedHeight(52);
        control->AddSegment(
            Widget::SegmentedControl::Icon::NoiseCancelling, tr("Noise cancelling"));
        control->AddSegment(Widget::SegmentedControl::Icon::Off, tr("Off"));
        control->AddSegment(Widget::SegmentedControl::Icon::Transparency, tr("Transparency"));
        const auto track =
            colors.dark ? colors.mainSurface.lighter(170) : colors.mainSurface.darker(106);
        control->SetColors({
            .track = track,
            .pill = colors.accent,
            .text = colors.mainText,
            .selectedText = colors.accentText,
            .hover = colors.dark ? track.lighter(125) : track.darker(106),
        });
        control->SetSelected(static_cast<int>(*presentation.noiseMode), false);
        control->setEnabled(presentation.noiseEnabled);
        connect(control, &Widget::SegmentedControl::SegmentClicked, this, [this](int index) {
            if (_noiseControl) {
                _noiseControl->SetSelected(index);
            }
            emit NoiseModeRequested(static_cast<Core::Buds::NoiseMode>(index));
        });
        _noiseControl = control;

        box->addWidget(title);
        box->addWidget(control);
        _layout->addWidget(noise);
    }

    // Phone
    AddSeparator();
    AddSectionTitle(tr("Phone"));
    auto *phone = AddRow("phone");
    phone->SetGlyph(Widget::PanelRow::Glyph::Phone);
    phone->SetLit(presentation.phone.connected);
    phone->SetTitle(presentation.phone.name);
    phone->SetDetail(presentation.phone.detail);
    if (presentation.phoneBattery.has_value()) {
        phone->SetTrailing(QString{"%1%"}.arg(*presentation.phoneBattery));
    }
    phone->SetChevron(_phoneExpanded);
    connect(phone, &QAbstractButton::clicked, this, [this] {
        _phoneExpanded = !_phoneExpanded;
        if (_phoneExpanded) {
            emit PhoneChoicesRequested();
        }
        Rebuild();
    });
    if (_phoneExpanded) {
        for (const auto &choice : presentation.phoneChoices) {
            auto *row = AddRow(QString{"phoneChoice:%1"}.arg(choice.address));
            row->SetIndent(kChoiceIndent);
            row->SetTitle(choice.name);
            row->SetCheckMark(choice.selected);
            connect(row, &QAbstractButton::clicked, this, [this, address = choice.address] {
                CloseThen([this, address] { emit PhoneChosen(address); });
            });
        }
    }
    if (presentation.watch.visible) {
        // Tells only; there is nothing to do with the watch from here.
        auto *watch = AddRow("watch");
        watch->setAttribute(Qt::WA_TransparentForMouseEvents);
        watch->SetGlyph(Widget::PanelRow::Glyph::Watch);
        watch->SetLit(presentation.watch.connected);
        watch->SetTitle(presentation.watch.name);
        watch->SetDetail(presentation.watch.detail);
        watch->SetTrailing(presentation.watch.heartRate);
    }
    if (presentation.phone.visible) {
        auto *notifications = AddRow("phoneNotifications");
        notifications->SetTitle(tr("Show phone notifications"));
        notifications->SetSwitch(presentation.phoneNotifications);
        connect(
            notifications, &Widget::PanelRow::Toggled, this, &TrayPanel::PhoneNotificationsToggled);
    }

    // The rest
    AddSeparator();
    auto *latency = AddRow("lowAudioLatency");
    latency->SetTitle(tr("Low audio latency (may cause hiss)"));
    latency->SetSwitch(presentation.lowAudioLatency);
    connect(latency, &Widget::PanelRow::Toggled, this, &TrayPanel::LowAudioLatencyToggled);

    auto *settings = AddRow("settings");
    settings->SetTitle(tr("Settings..."));
    connect(settings, &QAbstractButton::clicked, this, [this] {
        CloseThen([this] { emit SettingsRequested(); });
    });

    auto *footer = new QWidget{this};
    auto *footerLayout = new QHBoxLayout{footer};
    footerLayout->setContentsMargins(0, 0, 0, 0);
    footerLayout->setSpacing(0);
    for (const auto &[name, text, signal] : {
             std::tuple{"about", tr("About"), &TrayPanel::AboutRequested},
             std::tuple{"quit", tr("Quit"), &TrayPanel::QuitRequested},
         })
    {
        auto *row = new Widget::PanelRow{footer};
        row->setObjectName(name);
        row->SetTitle(text);
        connect(row, &QAbstractButton::clicked, this, [this, signal] {
            CloseThen([this, signal] { emit(this->*signal)(); });
        });
        footerLayout->addWidget(row);
    }
    _layout->addWidget(footer);

    // Rows added to a panel on show would only appear on the next turn of the event loop, and
    // until then the layout leaves them out of its size.
    for (int i = 0; i < _layout->count(); ++i) {
        if (auto *widget = _layout->itemAt(i)->widget()) {
            widget->show();
        }
    }
    FitToContent();
    update();
}

Widget::PanelRow *TrayPanel::AddRow(const QString &objectName)
{
    auto *row = new Widget::PanelRow{this};
    row->setObjectName(objectName);
    _layout->addWidget(row);
    return row;
}

void TrayPanel::AddSectionTitle(const QString &text)
{
    auto *label = new QLabel{text, this};
    auto font = label->font();
    font.setPointSizeF(8.5);
    font.setWeight(QFont::DemiBold);
    label->setFont(font);
    label->setContentsMargins(kTextLeft, 4, kTextLeft, 2);
    Utils::Qt::SetPaletteColor(
        label, QPalette::WindowText, Theme::Manager::Instance().Colors().mainTextSecondary);
    _layout->addWidget(label);
}

void TrayPanel::AddSeparator()
{
    _layout->addWidget(new Separator{this});
}

void TrayPanel::FitToContent()
{
    _layout->activate();
    const int height = _layout->sizeHint().height();
    setFixedHeight(height);
    // Opened above the tray, it grows and shrinks upwards.
    if (isVisible() && _bottom.has_value()) {
        move(x(), *_bottom - height);
    }
}

void TrayPanel::CloseThen(std::function<void()> action)
{
    close();
    // After the click is done with the row, which the next rebuild may delete.
    QTimer::singleShot(0, this, std::move(action));
}

void TrayPanel::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    Theme::PaintCardSurface(painter, QRectF{rect()}, kRadius);
}

void TrayPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}

void TrayPanel::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange) {
        Rebuild();
    }
    QWidget::changeEvent(event);
}

} // namespace Gui
