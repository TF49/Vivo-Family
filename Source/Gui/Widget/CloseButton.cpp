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

#include "CloseButton.h"

#include <QCoreApplication>
#include <QPainter>

#include "../Motion.h"
#include "../Theme.h"

namespace Gui::Widget {

CloseButton::CloseButton(QWidget *parent) : QAbstractButton{parent}
{
    setFixedSize(kSize, kSize);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setAccessibleName(QCoreApplication::translate("Gui::SettingsWindow", "Close"));

    for (auto *animation : {&_hoverAnimation, &_pressAnimation}) {
        animation->setDuration(Motion::kQuick);
        animation->setEasingCurve(Motion::Enter());
    }
    connect(&_hoverAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _hover = v.toReal();
        update();
    });
    connect(&_pressAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _press = v.toReal();
        update();
    });
    connect(
        this, &QAbstractButton::pressed, this, [this] { Animate(_pressAnimation, _press, 1.0); });
    connect(
        this, &QAbstractButton::released, this, [this] { Animate(_pressAnimation, _press, 0.0); });
}

void CloseButton::Animate(QVariantAnimation &animation, qreal &value, qreal to)
{
    animation.stop();
    if (!Motion::Enabled()) {
        value = to;
        update();
        return;
    }
    animation.setStartValue(value);
    animation.setEndValue(to);
    animation.start();
}

void CloseButton::enterEvent(QEnterEvent *event)
{
    Animate(_hoverAnimation, _hover, 1.0);
    QAbstractButton::enterEvent(event);
}

void CloseButton::hideEvent(QHideEvent *event)
{
    _hoverAnimation.stop();
    _pressAnimation.stop();
    _hover = _press = 0.0;
    QAbstractButton::hideEvent(event);
}

void CloseButton::leaveEvent(QEvent *event)
{
    Animate(_hoverAnimation, _hover, 0.0);
    QAbstractButton::leaveEvent(event);
}

void CloseButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    const auto &colors = Theme::Manager::Instance().Colors();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    const auto mix = [](const QColor &a, const QColor &b, qreal t) {
        return QColor::fromRgbF(
            a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
            a.blueF() + (b.blueF() - a.blueF()) * t);
    };

    // Pressed, the button sinks in a little, like a key.
    const QPointF center = QRectF{rect()}.center();
    const qreal scale = 1.0 - 0.1 * _press;
    painter.translate(center);
    painter.scale(scale, scale);
    painter.translate(-center);

    painter.setPen(Qt::NoPen);
    painter.setBrush(mix(
        mix(colors.mainCloseBg, colors.mainCloseHover, _hover), colors.mainClosePressed, _press));
    painter.drawEllipse(QRectF{rect()});

    constexpr qreal margin = 7.5;
    const QRectF cross = QRectF{rect()}.adjusted(margin, margin, -margin, -margin);
    painter.setPen(
        QPen{
            mix(colors.mainCloseGlyph, colors.mainText, _hover * 0.35), 2.0, Qt::SolidLine,
            Qt::RoundCap});
    painter.drawLine(cross.topLeft(), cross.bottomRight());
    painter.drawLine(cross.topRight(), cross.bottomLeft());
}

} // namespace Gui::Widget
