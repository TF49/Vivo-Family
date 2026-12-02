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

#include "Battery.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QPainter>
#include <QtMath>
#include <QPainterPath>
#include <QTimer>

#include "../Motion.h"

namespace Gui::Widget {

Battery::Battery(QWidget *parent) : QWidget{parent}
{
    // Add bold
    //
    auto currFont = font();
    currFont.setBold(true);
    setFont(currFont);

    setBatterySize(30, 13);

    // Runs linearly; `startSweep` shapes the motion so it can wait before it moves.
    _sweep.setStartValue(0.0);
    _sweep.setEndValue(1.0);
    connect(&_sweep, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        const qreal t = std::clamp(
            (v.toReal() - _sweepDelayShare) / (std::max)(1.0 - _sweepDelayShare, 0.001), 0.0, 1.0);
        static const QEasingCurve curve = Motion::Enter();
        _displayValue =
            _sweepFrom + (static_cast<qreal>(_value) - _sweepFrom) * curve.valueForProgress(t);
        update();
    });

    _boltPop.setDuration(420);
    _boltPop.setStartValue(0.0);
    _boltPop.setEndValue(1.0);
    _boltPop.setEasingCurve(Motion::Pop());
    connect(&_boltPop, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _boltScale = v.toReal();
        update();
    });

    // A slow breath while charging, like the light on a charging case.
    _boltBreathing.setDuration(1800);
    _boltBreathing.setLoopCount(-1);
    _boltBreathing.setKeyValueAt(0.0, 1.0);
    _boltBreathing.setKeyValueAt(0.5, 0.45);
    _boltBreathing.setKeyValueAt(1.0, 1.0);
    _boltBreathing.setEasingCurve(Motion::Breathe());
    connect(&_boltBreathing, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _boltBreath = v.toReal();
        update();
    });

    // Two beats: sin^2 peaks twice between 0 and 1.
    _alarmPulse.setDuration(1100);
    _alarmPulse.setStartValue(0.0);
    _alarmPulse.setEndValue(1.0);
    connect(&_alarmPulse, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        const qreal s = std::sin(2.0 * std::numbers::pi * v.toReal());
        _alarmLevel = s * s;
        update();
    });
    connect(&_alarmPulse, &QVariantAnimation::finished, this, [this] {
        _alarmLevel = 0.0;
        update();
    });

    _introBolt.setSingleShot(true);
    connect(&_introBolt, &QTimer::timeout, this, [this] {
        _boltPop.stop();
        _boltScale = 1.0;
        if (_isCharging && animates()) {
            _boltScale = 0.0;
            _boltPop.start();
        }
        update();
    });
    _introAlarm.setSingleShot(true);
    connect(&_introAlarm, &QTimer::timeout, this, [this] {
        if (_value <= _alarmValue && !_isCharging && animates()) {
            _alarmPulse.start();
        }
    });
}

bool Battery::animates() const
{
    return _animated && _shape == Shape::Ring && Motion::Enabled();
}

void Battery::setAnimated(bool animated)
{
    _animated = animated;
    if (!animates()) {
        _sweep.stop();
        _boltPop.stop();
        _alarmPulse.stop();
        _introBolt.stop();
        _introAlarm.stop();
        _displayValue = _value;
        _boltScale = 1.0;
        _alarmLevel = 0.0;
    }
    updateBreathing();
    update();
}

void Battery::playIntro(int delayMs)
{
    if (!animates()) {
        return;
    }
    startSweep(0.0, delayMs);
    _introBolt.stop();
    _introAlarm.stop();
    if (_isCharging) {
        _boltPop.stop();
        _boltScale = 0.0;
        // The bolt lands as the arc arrives.
        _introBolt.start(delayMs + Motion::kEmphasis / 2);
    }
    if (_value <= _alarmValue && !_isCharging) {
        _introAlarm.start(delayMs + Motion::kEmphasis);
    }
}

void Battery::startSweep(qreal from, int delayMs)
{
    _sweep.stop();
    _sweepFrom = from;
    _displayValue = from;
    const int total = delayMs + Motion::kEmphasis;
    _sweepDelayShare = static_cast<qreal>(delayMs) / total;
    _sweep.setDuration(total);
    _sweep.start();
    update();
}

void Battery::updateBreathing()
{
    const bool breathe = _isCharging && animates() && isVisible();
    if (breathe && _boltBreathing.state() != QAbstractAnimation::Running) {
        _boltBreathing.start();
    }
    else if (!breathe) {
        _boltBreathing.stop();
        _boltBreath = 1.0;
    }
}

void Battery::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updateBreathing();
}

void Battery::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    updateBreathing();
}

void Battery::paintEvent(QPaintEvent *event)
{
    QPainter painter{this};
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);

    if (_shape == Shape::Ring) {
        paintRing(painter);
    }
    else {
        paintBar(painter);
    }
}

void Battery::paintBar(QPainter &painter)
{
    QFontMetrics fontMetrics{this->fontMetrics()};

    qreal headWidth = getHeadWidth();

    _batteryRect =
        QRectF{_borderWidth, _borderWidth, _batterySize.width() - headWidth, _batterySize.height()};

    if (_isShowText) {
        _textRect = QRectF{
            _batteryRect.left(), _batteryRect.bottom() + _textPadding, (qreal)width(),
            (qreal)fontMetrics.height()};
    }

    _chargingRect = QRectF{
        _batteryRect.right() + headWidth + ChargingPadding, _batteryRect.top(),
        getChargingIconWidth(), _batterySize.height()};

    _headRect = QRectF{
        _batteryRect.right(), _batteryRect.bottom() / 3.0, headWidth, _batteryRect.bottom() / 3.0};

    drawBorder(painter);
    drawBackground(painter);
    drawHead(painter);
    drawChargingIcon(painter);
    drawText(painter);
}

void Battery::paintRing(QPainter &painter)
{
    // Ring on top, centred; label underneath. `_batterySize` is the ring's diameter.
    const qreal diameter = qMin(_batterySize.width(), _batterySize.height());
    const qreal penWidth = qMax(diameter * 0.09, 2.0);
    const QRectF ringRect{
        (width() - diameter) / 2.0 + penWidth / 2.0, kRingHaloRoom + penWidth / 2.0,
        diameter - penWidth, diameter - penWidth};

    painter.save();
    if (_alarmLevel > 0.0) {
        // The low-battery beat: the ring swells and a halo of the alarm colour flares behind it.
        const QPointF center = ringRect.center();
        QColor halo = _alarmColor;
        halo.setAlphaF(0.22 * _alarmLevel);
        painter.setPen(Qt::NoPen);
        painter.setBrush(halo);
        const qreal haloRadius = diameter / 2.0 + penWidth * 1.2 * _alarmLevel;
        painter.drawEllipse(center, haloRadius, haloRadius);

        const qreal scale = 1.0 + 0.06 * _alarmLevel;
        painter.translate(center);
        painter.scale(scale, scale);
        painter.translate(-center);
    }
    drawRingTrack(painter, ringRect, penWidth);
    drawRingProgress(painter, ringRect, penWidth);
    if (_glyph != Glyph::None) {
        drawRingGlyph(painter, ringRect);
    }
    else {
        drawRingBolt(painter, ringRect);
    }
    painter.restore();

    if (_isShowText) {
        const QFontMetricsF metrics{getRingLabelFont()};
        const QRectF labelRect{
            0.0, kRingHaloRoom + diameter + _textPadding, (qreal)width(), metrics.height()};
        drawRingLabel(painter, labelRect);
    }
}

void Battery::drawRingTrack(QPainter &painter, const QRectF &rect, qreal penWidth)
{
    painter.save();
    {
        QColor track{_borderColor};
        track.setAlphaF(0.35);
        painter.setPen(QPen{track, penWidth, Qt::SolidLine, Qt::FlatCap});
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(rect);
    }
    painter.restore();
}

void Battery::drawRingProgress(QPainter &painter, const QRectF &rect, qreal penWidth)
{
    if (_displayValue <= _minValue || _maxValue <= _minValue) {
        return;
    }

    painter.save();
    {
        const qreal fraction =
            qBound(0.0, (_displayValue - _minValue) / qreal(_maxValue - _minValue), 1.0);
        // Qt angles are in 1/16 degree, counter-clockwise; start at 12 o'clock and go clockwise.
        constexpr int kStartAngle = 90 * 16;
        const int spanAngle = -qRound(fraction * 360.0 * 16.0);

        painter.setPen(QPen{getLevelColor(), penWidth, Qt::SolidLine, Qt::RoundCap});
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(rect, kStartAngle, spanAngle);
    }
    painter.restore();
}

void Battery::drawRingBolt(QPainter &painter, const QRectF &rect)
{
    if (!_isCharging || _boltScale <= 0.0) {
        return;
    }

    painter.save();
    {
        const qreal boltHeight = rect.height() * 0.5 * _boltScale;
        const qreal boltWidth = boltHeight * 0.62;
        const QRectF boltRect{
            rect.center().x() - boltWidth / 2.0, rect.center().y() - boltHeight / 2.0, boltWidth,
            boltHeight};
        painter.setOpacity(painter.opacity() * _boltBreath);
        drawChargingGlyph(painter, boltRect, getLevelColor());
    }
    painter.restore();
}

void Battery::drawRingLabel(QPainter &painter, const QRectF &rect)
{
    painter.save();
    {
        const QFont font = getRingLabelFont();
        const QFontMetricsF metrics{font};
        // Counts along with the arc.
        const QString text = QString{"%1%"}.arg(qRound(_displayValue));
        const qreal badgeWidth = getRingBadgeWidth(metrics);
        // With a glyph in the ring, a charging bolt leads the percentage instead.
        const bool bolt = _glyph != Glyph::None && _isCharging && _boltScale > 0.0;
        const qreal boltWidth = bolt ? getRingBoltWidth(metrics) : 0.0;
        const qreal textWidth = metrics.horizontalAdvance(text);
        const qreal left = rect.center().x() - (badgeWidth + boltWidth + textWidth) / 2.0;

        if (badgeWidth > 0.0) {
            const qreal side = metrics.height() * kBadgeShare;
            drawBadge(painter, QRectF{left, rect.center().y() - side / 2.0, side, side});
        }
        if (bolt) {
            const qreal height = metrics.height() * 0.62 * _boltScale;
            const qreal width = height * 0.62;
            const QPointF centre{
                left + badgeWidth + metrics.height() * 0.62 * 0.62 / 2.0, rect.center().y()};
            painter.save();
            painter.setOpacity(painter.opacity() * _boltBreath);
            drawChargingGlyph(
                painter,
                QRectF{centre.x() - width / 2.0, centre.y() - height / 2.0, width, height},
                getLevelColor());
            painter.restore();
        }

        painter.setFont(font);
        painter.drawText(
            QRectF{left + badgeWidth + boltWidth, rect.top(), textWidth, rect.height()},
            Qt::AlignLeft | Qt::AlignVCenter, text);
    }
    painter.restore();
}

void Battery::drawRingGlyph(QPainter &painter, const QRectF &rect)
{
    painter.save();
    {
        const QColor color = palette().color(QPalette::WindowText);
        const qreal side = rect.width() * 0.46;
        const QRectF box{
            rect.center().x() - side / 2.0, rect.center().y() - side / 2.0, side, side};
        const qreal stroke = qMax(side * 0.09, 1.4);

        switch (_glyph) {
        case Glyph::Phone: {
            // Upright, with the earpiece slot at the top.
            const QRectF body{box.center().x() - side * 0.29, box.top(), side * 0.58, side};
            const QRectF inset = body.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2);
            painter.setPen(QPen{color, stroke});
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(inset, inset.width() * 0.26, inset.width() * 0.26);
            painter.setPen(QPen{color, stroke * 0.8, Qt::SolidLine, Qt::RoundCap});
            const qreal slotY = body.top() + side * 0.16;
            painter.drawLine(
                QPointF{body.center().x() - side * 0.07, slotY},
                QPointF{body.center().x() + side * 0.07, slotY});
            break;
        }
        case Glyph::LeftEarbud:
        case Glyph::RightEarbud: {
            // A bud with its stem hanging down; the right one is the left one mirrored.
            if (_glyph == Glyph::RightEarbud) {
                painter.translate(box.center().x() * 2.0, 0.0);
                painter.scale(-1.0, 1.0);
            }
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            const qreal head = side * 0.52;
            const QRectF bud{box.left() + side * 0.14, box.top(), head, head};
            painter.drawEllipse(bud);
            const qreal stem = side * 0.2;
            painter.drawRoundedRect(
                QRectF{bud.right() - stem, bud.center().y(), stem, box.bottom() - bud.center().y()},
                stem / 2.0, stem / 2.0);
            break;
        }
        case Glyph::Case: {
            // The closed case from the front, with the lid seam near the top.
            const qreal height = side * 0.74;
            const QRectF body{box.left(), box.center().y() - height / 2.0, side, height};
            const QRectF inset = body.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2);
            painter.setPen(QPen{color, stroke});
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(inset, height * 0.3, height * 0.3);
            const qreal seam = body.top() + height * 0.32;
            painter.drawLine(QPointF{inset.left(), seam}, QPointF{inset.right(), seam});
            break;
        }
        case Glyph::Watch: {
            // The face, upright and rounded, with the straps going off above and below it.
            const qreal faceWidth = side * 0.64;
            const qreal faceHeight = side * 0.7;
            const QRectF face{
                box.center().x() - faceWidth / 2.0, box.center().y() - faceHeight / 2.0, faceWidth,
                faceHeight};
            const qreal strapWidth = faceWidth * 0.58;
            const qreal strapLength = face.top() - box.top() + stroke;
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            for (const qreal top : {box.top(), face.bottom() - stroke}) {
                painter.drawRoundedRect(
                    QRectF{box.center().x() - strapWidth / 2.0, top, strapWidth, strapLength},
                    stroke * 0.7, stroke * 0.7);
            }
            const QRectF inset = face.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2);
            painter.setPen(QPen{color, stroke});
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(inset, inset.width() * 0.3, inset.width() * 0.3);
            break;
        }
        case Glyph::None:
            break;
        }
    }
    painter.restore();
}

qreal Battery::getRingBoltWidth(const QFontMetricsF &metrics) const
{
    return _glyph == Glyph::None
               ? 0.0
               : metrics.height() * 0.62 * 0.62 + metrics.horizontalAdvance(" ");
}

void Battery::drawBadge(QPainter &painter, const QRectF &rect)
{
    painter.save();
    {
        const QColor fill = palette().color(QPalette::WindowText);
        const QColor cutout = palette().color(QPalette::Window);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);

        switch (_badge) {
        case Badge::Left:
        case Badge::Right: {
            painter.drawEllipse(rect);
            QFont letter = getRingLabelFont();
            letter.setWeight(QFont::Bold);
            letter.setPointSizeF(letter.pointSizeF() * 0.64);
            painter.setFont(letter);
            painter.setPen(cutout);
            painter.drawText(rect, Qt::AlignCenter, _badge == Badge::Left ? "L" : "R");
            break;
        }
        case Badge::Case: {
            // Closed case seen from the front: a rounded box with the lid seam near the top.
            const qreal boxHeight = rect.height() * 0.72;
            const QRectF box{
                rect.left(), rect.center().y() - boxHeight / 2.0, rect.width(), boxHeight};
            painter.drawRoundedRect(box, boxHeight * 0.28, boxHeight * 0.28);
            painter.setBrush(cutout);
            const qreal seam = qMax(boxHeight * 0.12, 1.0);
            painter.drawRect(
                QRectF{
                    box.left() + seam, box.top() + boxHeight * 0.32, box.width() - seam * 2.0,
                    seam});
            break;
        }
        case Badge::None:
            break;
        }
    }
    painter.restore();
}

void Battery::drawChargingGlyph(QPainter &painter, const QRectF &rect, const QColor &color)
{
    // Same silhouette as `drawChargingIcon`, expressed in unit coordinates so it can be
    // placed anywhere.
    QPainterPath path;
    path.moveTo(0.62, 0.0);
    path.lineTo(0.0, 0.58);
    path.lineTo(0.42, 0.58);
    path.lineTo(0.30, 1.0);
    path.lineTo(1.0, 0.40);
    path.lineTo(0.56, 0.40);
    path.closeSubpath();

    QTransform transform;
    transform.translate(rect.left(), rect.top());
    transform.scale(rect.width(), rect.height());

    painter.setPen(Qt::NoPen);
    painter.fillPath(transform.map(path), QBrush{color});
}

QFont Battery::getRingLabelFont() const
{
    // Medium rather than the bar's bold, with tabular figures so a counting number keeps still.
    QFont font = this->font();
    font.setWeight(QFont::Medium);
    font.setFeature(QFont::Tag{"tnum"}, 1);
    return font;
}

qreal Battery::getRingBadgeWidth(const QFontMetricsF &metrics) const
{
    return _badge == Badge::None ? 0.0
                                 : metrics.height() * kBadgeShare + metrics.horizontalAdvance(" ");
}

QColor Battery::getLevelColor() const
{
    return _value > _alarmValue ? _normalColor : _alarmColor;
}

void Battery::drawBorder(QPainter &painter)
{
    painter.save();
    {
        painter.setPen(QPen{_borderColor, _borderWidth});
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(_batteryRect, _borderRadius, _borderRadius);
    }
    painter.restore();
}

void Battery::drawBackground(QPainter &painter)
{
    if (_value <= _minValue) {
        return;
    }

    painter.save();
    {
        qreal margin = /*qMin(width(), height()) / 20.0*/ 1.0;
        qreal unit = (_batteryRect.width() - (margin * 2.0)) / 100.0;
        qreal width = _value * unit;

        QRectF rect{
            _batteryRect.left() + margin, _batteryRect.top() + margin, width,
            _batteryRect.height() - margin * 2};

        painter.setPen(Qt::NoPen);
        painter.setBrush(QBrush{_value /*>=*/ > _alarmValue ? _normalColor : _alarmColor});
        painter.drawRoundedRect(rect, _backgroundRadius, _backgroundRadius);
    }
    painter.restore();
}

void Battery::drawHead(QPainter &painter)
{
    painter.save();
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QBrush{_borderColor});
        painter.drawRoundedRect(_headRect, _headRadius, _headRadius);
    }
    painter.restore();
}

void Battery::drawChargingIcon(QPainter &painter)
{
    if (!_isCharging) {
        return;
    }

    painter.save();
    {
        constexpr qreal innerPadding = 2.0;

        QPainterPath path;

        QPointF pointStart{_chargingRect.right() - innerPadding, _chargingRect.top()};
        QPointF pointL1{
            _chargingRect.left(),
            _chargingRect.bottom() - _chargingRect.height() / 2.0 + innerPadding / 2.0};
        QPointF pointR1{
            _chargingRect.left() + _chargingRect.width() / 2.0 + innerPadding / 2.0,
            _chargingRect.bottom() - _chargingRect.height() / 2.0 - innerPadding / 2.0};
        QPointF pointL2{
            _chargingRect.left() + _chargingRect.width() / 2.0 - innerPadding / 2.0,
            _chargingRect.bottom() - _chargingRect.height() / 2.0 + innerPadding / 2.0};
        QPointF pointR2{
            _chargingRect.right(),
            _chargingRect.bottom() - _chargingRect.height() / 2.0 - innerPadding / 2.0};
        QPointF pointEnd{_chargingRect.left() + innerPadding, _chargingRect.bottom()};

        path.moveTo(pointStart);
        path.lineTo(pointL1);
        path.lineTo(pointL2);
        path.lineTo(pointEnd);
        path.lineTo(pointR2);
        path.lineTo(pointR1);
        path.lineTo(pointStart);

        painter.setPen(Qt::NoPen);
        painter.fillPath(path, QBrush{_chargingIconColor});
    }
    painter.restore();
}

void Battery::drawText(QPainter &painter)
{
    if (!_isShowText) {
        return;
    }

    painter.save();
    {
        QTextOption textOption;
        textOption.setWrapMode(QTextOption::NoWrap);

        painter.drawText(_textRect, QString{"%1%"}.arg(_value), textOption);
    }
    painter.restore();
}

auto Battery::getShape() const -> Shape
{
    return _shape;
}

auto Battery::getBadge() const -> Badge
{
    return _badge;
}

void Battery::setBadge(Badge badge)
{
    if (_badge == badge) {
        return;
    }
    _badge = badge;
    updateFixedSize();
}

Battery::Glyph Battery::getGlyph() const
{
    return _glyph;
}

void Battery::setGlyph(Glyph glyph)
{
    if (_glyph == glyph) {
        return;
    }
    _glyph = glyph;
    updateFixedSize();
}

void Battery::setShape(Shape shape)
{
    if (_shape == shape) {
        return;
    }
    _shape = shape;
    setAnimated(_animated);
    updateFixedSize();
}

auto Battery::getMinValue() const -> ValueType
{
    return _minValue;
}

auto Battery::getMaxValue() const -> ValueType
{
    return _maxValue;
}

auto Battery::getAlarmValue() const -> ValueType
{
    return _alarmValue;
}

auto Battery::getValue() const -> ValueType
{
    return _value;
}

qreal Battery::getBorderWidth() const
{
    return _borderWidth;
}

qreal Battery::getBorderRadius() const
{
    return _borderRadius;
}

qreal Battery::getBackgroundRadius() const
{
    return _backgroundRadius;
}

qreal Battery::getHeadRadius() const
{
    return _headRadius;
}

QColor Battery::getBorderColor() const
{
    return _borderColor;
}

QColor Battery::getAlarmColor() const
{
    return _alarmColor;
}

QColor Battery::getNormalColor() const
{
    return _normalColor;
}

QColor Battery::getChargingIconColor() const
{
    return _chargingIconColor;
}

bool Battery::isCharging() const
{
    return _isCharging;
}

bool Battery::isShowText() const
{
    return _isShowText;
}

qreal Battery::getTextPadding() const
{
    return _textPadding;
}

// QSize Battery::sizeHint() const
//{
//    return QSize{30, 15};
//}

// QSize Battery::minimumSizeHint() const
//{
//    return QSize{30, 15};
//}

void Battery::setRange(ValueType minValue, ValueType maxValue)
{
    if (minValue >= maxValue) {
        return;
    }

    _minValue = minValue;
    _maxValue = maxValue;

    setValue(_value);
    update();
}

void Battery::setMinValue(ValueType value)
{
    setRange(value, _maxValue);
}

void Battery::setMaxValue(ValueType value)
{
    setRange(_minValue, value);
}

void Battery::setAlarmValue(ValueType value)
{
    if (_alarmValue == value) {
        return;
    }
    _alarmValue = value;
    update();
}

void Battery::setValue(ValueType value)
{
    value = std::clamp(value, _minValue, _maxValue);
    if (_value == value) {
        return;
    }

    const auto previous = _value;
    _value = value;
    if (animates() && isVisible()) {
        startSweep(_displayValue, 0);
        // Crossing down into the alarm range is worth one beat, never a loop.
        if (previous > _alarmValue && _value <= _alarmValue && !_isCharging) {
            _alarmPulse.start();
        }
    }
    else if (!isSweeping()) {
        _displayValue = _value;
    }
    update();

    Q_EMIT valueChanged(_value);
}

void Battery::setBorderWidth(qreal value)
{
    if (_borderWidth == value) {
        return;
    }
    _borderWidth = value;
    update();
}

void Battery::setBorderRadius(qreal value)
{
    if (_borderRadius == value) {
        return;
    }
    _borderRadius = value;
    update();
}

void Battery::setBackgroundRadius(qreal value)
{
    if (_backgroundRadius == value) {
        return;
    }
    _backgroundRadius = value;
    update();
}

void Battery::setHeadRadius(qreal value)
{
    if (_headRadius == value) {
        return;
    }
    _headRadius = value;
    update();
}

void Battery::setBorderColor(const QColor &value)
{
    if (_borderColor == value) {
        return;
    }
    _borderColor = value;
    update();
}

void Battery::setAlarmColor(const QColor &value)
{
    if (_alarmColor == value) {
        return;
    }
    _alarmColor = value;
    update();
}

void Battery::setNormalColor(const QColor &value)
{
    if (_normalColor == value) {
        return;
    }
    _normalColor = value;
    update();
}

void Battery::setChargingIconColor(const QColor &value)
{
    if (_chargingIconColor == value) {
        return;
    }
    _chargingIconColor = value;
    update();
}

void Battery::setCharging(bool value)
{
    if (_isCharging == value) {
        return;
    }
    _isCharging = value;
    _boltPop.stop();
    _boltScale = 1.0;
    if (_isCharging && animates() && isVisible()) {
        _boltScale = 0.0;
        _boltPop.start();
    }
    updateBreathing();
    update();

    Q_EMIT chargingStateChanged(_isCharging);
}

void Battery::setShowText(bool value)
{
    if (_isShowText == value) {
        return;
    }
    _isShowText = value;
    // The label takes room below the gauge: without it the widget is only as tall as the gauge.
    updateFixedSize();
}

void Battery::setTextPadding(qreal value)
{
    if (_textPadding == value) {
        return;
    }
    _textPadding = value;
    updateFixedSize();
}

void Battery::setBatterySize(int width, int height)
{
    _batterySize = QSizeF{(qreal)width, (qreal)height};
    updateFixedSize();
}

void Battery::updateFixedSize()
{
    if (_shape == Shape::Ring) {
        const qreal diameter = qMin(_batterySize.width(), _batterySize.height());
        const QFontMetricsF metrics{getRingLabelFont()};
        // The bolt's room is kept while not charging too, so a ring never shifts when plugged in.
        const qreal labelWidth = getRingBadgeWidth(metrics) + getRingBoltWidth(metrics) +
                                 metrics.horizontalAdvance("100%");
        setFixedSize(
            qCeil(qMax(diameter, labelWidth)),
            qCeil(
                kRingHaloRoom + diameter +
                (_isShowText ? (_textPadding + metrics.height()) : 0.0)));
    }
    else {
        QFontMetrics fontMetrics{this->fontMetrics()};
        setFixedSize(
            qRound(
                _batterySize.width() + getChargingIconWidth() + getHeadWidth() + ChargingPadding),
            qRound(
                _batterySize.height() + (_isShowText ? (fontMetrics.height() + _textPadding) : 0)));
    }
    update();
}

qreal Battery::getHeadWidth() const
{
    return qMax(_batterySize.width() / 15.0, 3.0);
}

qreal Battery::getChargingIconWidth() const
{
    return (_batterySize.height()) / 2.0;
}
} // namespace Gui::Widget
