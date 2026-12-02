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

#include "DeviceScene.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QPainter>

#include "../Motion.h"

namespace Gui::Widget {

namespace {

// The artwork's own units: a bud is 60x104, the case 120x100 with its slots centred at x 38 and
// 82, where the front shell begins at y 42.
constexpr QSizeF kBudSize{60, 104};
constexpr QSizeF kCaseSize{120, 100};
constexpr QPointF kBudHeadCenter{30, 27};
constexpr qreal kLeftSlotX = 38, kRightSlotX = 82, kSlotHeadY = 29;
constexpr qreal kBudInCaseScale = 0.5;

// Layout inside the widget. The composition follows how many earbuds stand out of the case: none
// puts the case alone in the middle, one stands it beside the case, two stand left of the case.
constexpr qreal kSceneCenterX = 140;
constexpr qreal kCaseBottom = 104;
constexpr qreal kCaseScaleAlone = 1.02, kCaseScaleBeside = 0.9;
constexpr qreal kCaseCenterOneOut = 190, kCaseCenterTwoOut = 220;
constexpr qreal kBudOutScale = 0.98;
constexpr qreal kBudOutTop = 6;
constexpr qreal kLoneBudCenterX = 84;
constexpr qreal kLeftOutCenterX = 58, kRightOutCenterX = 126;
constexpr qreal kBudOutTilt = 9.0; // degrees, the heads leaning towards each other

constexpr qreal kHeldOpacity = 0.5;

// The status light, in the case artwork's units.
constexpr QPointF kLightCenter{60, 62};
constexpr qreal kLightRadius = 2.4, kLightHaloRadius = 5;
const QColor kLightColor{"#5FD48A"};

// Dormant: how opaque the drained scene is, and how far it drifts up and down.
constexpr qreal kDormantOpacity = 0.5;
constexpr qreal kFloatAmplitude = 2.5;
constexpr int kFloatPeriod = 4200;
constexpr qreal kMoveLift = 16;
constexpr qreal kSinkPoint = 0.78;

qreal Lerp(qreal from, qreal to, qreal t)
{
    return from + (to - from) * t;
}

} // namespace

QString DeviceScene::ArtworkDirectory(Core::Buds::DeviceColor color)
{
    return QStringLiteral(":/Resource/Image/Device/") + Core::Buds::ToSettingName(color);
}

DeviceScene::DeviceScene(QWidget *parent) : QWidget{parent}
{
    setFixedSize(kSize);
    setAttribute(Qt::WA_TranslucentBackground);

    const auto directory = ArtworkDirectory(_color);
    _bud.load(directory + "/TWS_5e_Bud.svg");
    _caseBack.load(directory + "/TWS_5e_CaseBack.svg");
    _caseFront.load(directory + "/TWS_5e_CaseFront.svg");

    _colorAnimation.setDuration(280);
    _colorAnimation.setEasingCurve(QEasingCurve::InOutQuad);
    _colorAnimation.setStartValue(1.0);
    _colorAnimation.setEndValue(0.0);
    connect(&_colorAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _colorFade = v.toReal();
        update();
    });
    connect(&_colorAnimation, &QVariantAnimation::finished, this, [this] {
        _previousColor = {};
        update();
    });

    _left = _right = TargetOf(true, false);
    // Eased at both ends: an earbud is lifted out, carried over and set down.
    _animation.setDuration(kMoveDuration);
    _animation.setEasingCurve(QEasingCurve::InOutCubic);
    _animation.setStartValue(0.0);
    _animation.setEndValue(1.0);
    connect(&_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal t = value.toReal();
        _left = {
            Lerp(_leftFrom.inCase, _leftTo.inCase, t), Lerp(_leftFrom.opacity, _leftTo.opacity, t)};
        _right = {
            Lerp(_rightFrom.inCase, _rightTo.inCase, t),
            Lerp(_rightFrom.opacity, _rightTo.opacity, t)};
        Invalidate();
    });
    connect(&_animation, &QVariantAnimation::finished, this, [this] {
        // An earbud that just went into its slot makes the case settle with a blink.
        const bool landed = (_leftFrom.inCase < 1.0 && _leftTo.inCase >= 1.0) ||
                            (_rightFrom.inCase < 1.0 && _rightTo.inCase >= 1.0);
        if (landed && Motion::Enabled()) {
            _settleAnimation.stop();
            _settleAnimation.start();
        }
    });

    _dormantAnimation.setDuration(Motion::kGentle);
    _dormantAnimation.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&_dormantAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _dormant = v.toReal();
        Invalidate();
    });
    connect(&_dormantAnimation, &QVariantAnimation::finished, this, [this] { UpdateFloating(); });

    _settleAnimation.setDuration(320);
    _settleAnimation.setStartValue(0.0);
    _settleAnimation.setEndValue(1.0);
    connect(&_settleAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        const qreal s = std::sin(std::numbers::pi * v.toReal());
        _settle = s;
        _flash = s;
        Invalidate();
    });

    _wakeAnimation.setDuration(Motion::kEmphasis);
    _wakeAnimation.setStartValue(0.0);
    _wakeAnimation.setEndValue(1.0);
    connect(&_wakeAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        static const QEasingCurve grow = Motion::Pop();
        const qreal t = v.toReal();
        _wake = Lerp(0.94, 1.0, grow.valueForProgress(std::clamp(t / 0.7, 0.0, 1.0)));
        // The light comes on bright, then settles to its usual glow.
        _flash = 1.2 * std::sin(std::numbers::pi * t);
        Invalidate();
    });

    _floatAnimation.setDuration(kFloatPeriod);
    _floatAnimation.setLoopCount(-1);
    _floatAnimation.setStartValue(0.0);
    _floatAnimation.setEndValue(1.0);
    connect(&_floatAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _float = -kFloatAmplitude * std::sin(2.0 * std::numbers::pi * v.toReal());
        update(); // the cached picture only moves
    });
}

void DeviceScene::Invalidate()
{
    _dormantCacheValid = false;
    update();
}

qreal DeviceScene::LightLevel() const
{
    return (1.0 - _dormant) * (1.0 + _flash);
}

void DeviceScene::SetDormant(bool dormant, bool animate)
{
    if (dormant == _dormantTarget && _dormantAnimation.state() != QAbstractAnimation::Running) {
        return;
    }
    _dormantTarget = dormant;
    _dormantAnimation.stop();

    if (!animate || !isVisible() || !Motion::Enabled()) {
        _dormant = dormant ? 1.0 : 0.0;
        _wakeAnimation.stop();
        _wake = 1.0;
        _flash = 0.0;
        UpdateFloating();
        Invalidate();
        return;
    }

    _dormantAnimation.setStartValue(_dormant);
    _dormantAnimation.setEndValue(dormant ? 1.0 : 0.0);
    _dormantAnimation.start();
    UpdateFloating();
    if (!dormant) {
        _wakeAnimation.stop();
        _wakeAnimation.start();
    }
}

void DeviceScene::UpdateFloating()
{
    // Only a settled, visible dormant scene floats: the drift costs a repaint every frame.
    const bool floating = _dormantTarget && _dormant >= 1.0 && isVisible() && Motion::Enabled();
    if (floating && _floatAnimation.state() != QAbstractAnimation::Running) {
        _floatAnimation.start();
    }
    else if (!floating && _floatAnimation.state() == QAbstractAnimation::Running) {
        _floatAnimation.stop();
        _float = 0.0;
        update();
    }
}

void DeviceScene::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    UpdateFloating();
}

void DeviceScene::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    UpdateFloating();
}

DeviceScene::BudAnimation DeviceScene::TargetOf(bool inCase, bool inEar)
{
    return {inCase ? 1.0 : 0.0, inCase || inEar ? 1.0 : kHeldOpacity};
}

void DeviceScene::SetPlacement(const Placement &placement, bool animate)
{
    const auto leftTo = TargetOf(placement.leftInCase, placement.leftInEar);
    const auto rightTo = TargetOf(placement.rightInCase, placement.rightInEar);

    // State updates arrive in bursts (a wear change is followed by a battery report). Restarting
    // a move that already heads there would reset its pace and make it stutter.
    const bool running = _animation.state() == QAbstractAnimation::Running;
    if (running && leftTo == _leftTo && rightTo == _rightTo) {
        _placement = placement;
        return;
    }
    if (!running && leftTo == _left && rightTo == _right) {
        _placement = placement;
        return;
    }
    _placement = placement;

    _animation.stop();
    if (!animate || !isVisible() || !Motion::Enabled()) {
        _left = leftTo;
        _right = rightTo;
        Invalidate();
        return;
    }

    _leftFrom = _left;
    _rightFrom = _right;
    _leftTo = leftTo;
    _rightTo = rightTo;
    _animation.start();
}

void DeviceScene::SetColor(Core::Buds::DeviceColor color, bool animate)
{
    if (color == _color) {
        return;
    }

    _colorAnimation.stop();
    _previousColor = {};
    if (animate && isVisible()) {
        _previousColor = grab();
    }

    _color = color;
    const auto directory = ArtworkDirectory(color);
    _bud.load(directory + "/TWS_5e_Bud.svg");
    _caseBack.load(directory + "/TWS_5e_CaseBack.svg");
    _caseFront.load(directory + "/TWS_5e_CaseFront.svg");

    if (!_previousColor.isNull()) {
        _colorFade = 1.0;
        _colorAnimation.start();
    }
    Invalidate();
}

QRectF DeviceScene::CaseRect() const
{
    const qreal out = (1.0 - _left.inCase) + (1.0 - _right.inCase);
    const qreal firstOut = std::clamp(out, 0.0, 1.0);
    const qreal secondOut = std::clamp(out - 1.0, 0.0, 1.0);

    const qreal scale = Lerp(kCaseScaleAlone, kCaseScaleBeside, firstOut);
    const qreal centerX =
        Lerp(Lerp(kSceneCenterX, kCaseCenterOneOut, firstOut), kCaseCenterTwoOut, secondOut);
    const QSizeF size = kCaseSize * scale;
    return {centerX - size.width() / 2, kCaseBottom - size.height(), size.width(), size.height()};
}

qreal DeviceScene::OutCenterX(bool right) const
{
    // A bud stands alone beside the case until the other one comes out too.
    return right ? Lerp(kLoneBudCenterX, kRightOutCenterX, 1.0 - _left.inCase)
                 : Lerp(kLoneBudCenterX, kLeftOutCenterX, 1.0 - _right.inCase);
}

void DeviceScene::PaintBud(QPainter &painter, bool right, const BudAnimation &bud)
{
    // Out of the case: standing, tilted towards the other bud.
    const QPointF outHead{OutCenterX(right), kBudOutTop + kBudHeadCenter.y() * kBudOutScale};

    // In the case: small, its head resting in the slot.
    const QRectF caseRect = CaseRect();
    const qreal caseScale = caseRect.width() / kCaseSize.width();
    const qreal slotX = right ? kRightSlotX : kLeftSlotX;
    const QPointF inHead{
        caseRect.left() + slotX * caseScale, caseRect.top() + kSlotHeadY * caseScale};
    const qreal inScale = kBudInCaseScale * caseScale;

    const qreal t = bud.inCase;
    const qreal scale = Lerp(kBudOutScale, inScale, t);
    // Carried over on an arc rather than dragged along a line.
    const qreal lift = kMoveLift * std::sin(std::numbers::pi * t);
    const QPointF head{Lerp(outHead.x(), inHead.x(), t), Lerp(outHead.y(), inHead.y(), t) - lift};
    const qreal tilt = Lerp(kBudOutTilt, 0.0, t) * (right ? -1 : 1);

    painter.save();
    painter.setOpacity(painter.opacity() * bud.opacity);
    painter.translate(head);
    painter.rotate(tilt);
    painter.scale(right ? -scale : scale, scale);
    // Drawn around the head, so scaling and tilting keep the head in place.
    painter.translate(-kBudHeadCenter);
    _bud.render(&painter, QRectF{QPointF{0, 0}, kBudSize});
    painter.restore();
}

void DeviceScene::PaintLight(QPainter &painter, const QRectF &caseRect)
{
    const qreal level = LightLevel();
    if (level <= 0.01) {
        return;
    }
    const qreal scale = caseRect.width() / kCaseSize.width();
    const QPointF center = caseRect.topLeft() + kLightCenter * scale;

    painter.save();
    painter.setPen(Qt::NoPen);
    // The halo spreads and brightens while the light flashes.
    const qreal flash = (std::max)(0.0, level - 1.0);
    QColor halo = kLightColor;
    halo.setAlphaF(std::clamp(0.18 * level + 0.3 * flash, 0.0, 1.0));
    painter.setBrush(halo);
    const qreal haloRadius = (kLightHaloRadius + 4.0 * flash) * scale;
    painter.drawEllipse(center, haloRadius, haloRadius);
    QColor dot = kLightColor;
    dot.setAlphaF(std::clamp(level, 0.0, 1.0));
    painter.setBrush(dot);
    painter.drawEllipse(center, kLightRadius * scale, kLightRadius * scale);
    painter.restore();
}

void DeviceScene::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    if (_dormant <= 0.0) {
        PaintScene(painter);
    }
    else {
        // Drained of colour: the scene drawn once, then mixed towards its own grey.
        const qreal dpr = devicePixelRatioF();
        if (!_dormantCacheValid || _dormantCache.devicePixelRatio() != dpr) {
            QImage image{(QSizeF{size()} * dpr).toSize(), QImage::Format_ARGB32_Premultiplied};
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            {
                QPainter scenePainter{&image};
                scenePainter.setRenderHint(QPainter::Antialiasing);
                scenePainter.setRenderHint(QPainter::SmoothPixmapTransform);
                PaintScene(scenePainter);
            }
            for (int y = 0; y < image.height(); ++y) {
                auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const QRgb pixel = line[x];
                    // Premultiplied channels stay premultiplied when mixed with their grey.
                    const int grey =
                        (qRed(pixel) * 30 + qGreen(pixel) * 59 + qBlue(pixel) * 11) / 100;
                    const auto mix = [&](int channel) {
                        return qRound(channel + (grey - channel) * _dormant);
                    };
                    line[x] = qRgba(
                        mix(qRed(pixel)), mix(qGreen(pixel)), mix(qBlue(pixel)), qAlpha(pixel));
                }
            }
            _dormantCache = std::move(image);
            _dormantCacheValid = true;
        }
        painter.setOpacity(Lerp(1.0, kDormantOpacity, _dormant));
        painter.drawImage(QPointF{0, _float}, _dormantCache);
        painter.setOpacity(1.0);
    }

    // The old colour dissolving into the new one.
    if (!_previousColor.isNull() && _colorFade > 0.0) {
        painter.setOpacity(_colorFade);
        painter.drawPixmap(QPointF{0, 0}, _previousColor);
    }
}

void DeviceScene::PaintScene(QPainter &painter)
{
    const QRectF caseRect = CaseRect();

    // A soft shadow under each object grounds them on the card.
    const auto shadow = [&](QPointF center, qreal width, qreal alpha) {
        QRadialGradient gradient{center, width / 2};
        gradient.setColorAt(0, QColor{0, 0, 0, static_cast<int>(alpha * 255)});
        gradient.setColorAt(1, Qt::transparent);
        painter.save();
        painter.translate(center);
        painter.scale(1.0, 0.16);
        painter.translate(-center);
        painter.setPen(Qt::NoPen);
        painter.setBrush(gradient);
        painter.drawEllipse(center, width / 2, width / 2);
        painter.restore();
    };
    shadow({caseRect.center().x(), caseRect.bottom() - 1}, caseRect.width() * 1.05, 0.28);
    for (const bool right : {false, true}) {
        const auto &bud = right ? _right : _left;
        const qreal out = 1.0 - bud.inCase;
        if (out > 0.01) {
            shadow(
                {OutCenterX(right), kBudOutTop + kBudSize.height() * kBudOutScale - 2}, 46,
                0.22 * out * bud.opacity);
        }
    }

    // The case and what rests in it squash as an earbud lands and grow back as they wake, both
    // anchored on the case's bottom so it stays on the ground.
    painter.save();
    {
        const QPointF anchor{caseRect.center().x(), caseRect.bottom()};
        painter.translate(anchor);
        painter.scale(_wake * (1.0 + 0.014 * _settle), _wake * (1.0 - 0.03 * _settle));
        painter.translate(-anchor);
    }

    _caseBack.render(&painter, caseRect);

    // Earbuds on their way in or resting in the case go between the cradle and the front shell;
    // the ones standing out are drawn after the case so they are never covered by it.
    // A bud sinks behind the front shell only at the very end of its way in, so it travels over
    // the rim instead of through it.
    const bool leftInside = _left.inCase > kSinkPoint, rightInside = _right.inCase > kSinkPoint;
    if (leftInside) {
        PaintBud(painter, false, _left);
    }
    if (rightInside) {
        PaintBud(painter, true, _right);
    }
    _caseFront.render(&painter, caseRect);
    PaintLight(painter, caseRect);
    painter.restore();

    if (!leftInside) {
        PaintBud(painter, false, _left);
    }
    if (!rightInside) {
        PaintBud(painter, true, _right);
    }
}

} // namespace Gui::Widget
