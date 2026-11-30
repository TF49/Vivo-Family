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

#include "ToggleSwitch.h"

#include <QFocusEvent>
#include <QPainter>

#include "../Motion.h"
#include "../Theme.h"

namespace Gui::Widget {

namespace {

QColor Mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
        a.blueF() + (b.blueF() - a.blueF()) * t, a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

} // namespace

ToggleSwitch::ToggleSwitch(QWidget *parent) : QCheckBox{parent}
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);

    _slide.setDuration(Motion::kQuick + 60);
    _slide.setEasingCurve(Motion::Enter());
    connect(&_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _position = v.toReal();
        update();
    });

    _hoverAnimation.setDuration(Motion::kQuick);
    _hoverAnimation.setEasingCurve(Motion::Enter());
    connect(&_hoverAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _hover = v.toReal();
        update();
    });

    connect(this, &QAbstractButton::toggled, this, &ToggleSwitch::SlideTo);
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, [this] { update(); });
}

QSize ToggleSwitch::sizeHint() const
{
    // Room around the track for the focus ring.
    return kTrackSize + QSize{6, 6};
}

QSize ToggleSwitch::minimumSizeHint() const
{
    return sizeHint();
}

void ToggleSwitch::SlideTo(bool checked)
{
    const qreal target = checked ? 1.0 : 0.0;
    _slide.stop();
    // Settings loaded into a hidden window just sit in place.
    if (!isVisible() || !Motion::Enabled()) {
        _position = target;
        update();
        return;
    }
    _slide.setStartValue(_position);
    _slide.setEndValue(target);
    _slide.start();
}

QRectF ToggleSwitch::TrackRect() const
{
    const QSizeF track{kTrackSize};
    return {
        (width() - track.width()) / 2.0, (height() - track.height()) / 2.0, track.width(),
        track.height()};
}

bool ToggleSwitch::hitButton(const QPoint &position) const
{
    return rect().contains(position);
}

void ToggleSwitch::enterEvent(QEnterEvent *event)
{
    _hoverAnimation.stop();
    _hoverAnimation.setStartValue(_hover);
    _hoverAnimation.setEndValue(1.0);
    _hoverAnimation.setDuration(Motion::Enabled() ? Motion::kQuick : 1);
    _hoverAnimation.start();
    QCheckBox::enterEvent(event);
}

void ToggleSwitch::leaveEvent(QEvent *event)
{
    _hoverAnimation.stop();
    _hoverAnimation.setStartValue(_hover);
    _hoverAnimation.setEndValue(0.0);
    _hoverAnimation.setDuration(Motion::Enabled() ? Motion::kQuick : 1);
    _hoverAnimation.start();
    QCheckBox::leaveEvent(event);
}

void ToggleSwitch::hideEvent(QHideEvent *event)
{
    _hoverAnimation.stop();
    _hover = 0.0;
    QCheckBox::hideEvent(event);
}

void ToggleSwitch::focusInEvent(QFocusEvent *event)
{
    // A ring only for keyboard focus; a click needs no reminder of where it landed.
    _keyboardFocus = event->reason() == Qt::TabFocusReason ||
                     event->reason() == Qt::BacktabFocusReason ||
                     event->reason() == Qt::ShortcutFocusReason;
    QCheckBox::focusInEvent(event);
}

void ToggleSwitch::focusOutEvent(QFocusEvent *event)
{
    _keyboardFocus = false;
    QCheckBox::focusOutEvent(event);
}

void ToggleSwitch::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    // Follow the state also when it was set while the animation was not listening.
    if (!IsSliding()) {
        _position = isChecked() ? 1.0 : 0.0;
    }

    const auto &colors = Theme::Manager::Instance().Colors();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.45);
    }

    const QRectF track = TrackRect();
    const qreal radius = track.height() / 2.0;

    if (_keyboardFocus && hasFocus()) {
        QColor ring = colors.accent;
        ring.setAlphaF(0.45);
        painter.setPen(QPen{ring, 2.0});
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(track.adjusted(-2.5, -2.5, 2.5, 2.5), radius + 2.5, radius + 2.5);
    }

    // Off: an outlined track; on: filled with the accent. The fill follows the knob.
    const QColor offFill = Mix(colors.controlFill, colors.controlHover, _hover);
    const QColor onFill =
        _hover > 0.0 ? Mix(colors.accent, colors.accentHover, _hover) : colors.accent;
    painter.setPen(QPen{Mix(colors.controlBorder, onFill, _position), 1.0});
    painter.setBrush(Mix(offFill, onFill, _position));
    painter.drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), radius - 0.5, radius - 0.5);

    // The knob grows a little on hover and is larger when on, as in Windows 11.
    const qreal knob = (12.0 + 2.0 * _position + 1.0 * _hover) / 2.0;
    const qreal travel = track.width() - track.height();
    const QPointF center{track.left() + radius + travel * _position, track.center().y()};
    painter.setPen(Qt::NoPen);
    painter.setBrush(Mix(colors.textSecondary, colors.accentText, _position));
    painter.drawEllipse(center, knob, knob);
}

} // namespace Gui::Widget
