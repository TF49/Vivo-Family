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

#include "SegmentedControl.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QEasingCurve>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "../Motion.h"

namespace Gui::Widget {

namespace {

constexpr qreal kPillInset = 3;
constexpr qreal kIconSize = 18;

// The leading edge gets there first (at this share of the way) and overshoots a little...
constexpr qreal kLeadShare = 0.78;
constexpr qreal kLeadOvershoot = 1.35;
// ...the trailing edge sets off this late and arrives at the end.
constexpr qreal kTrailDelay = 0.16;
// How much thinner the pill gets per segment width it is stretched by, and at most.
constexpr qreal kSquashPerStretch = 0.2;
constexpr qreal kMaxSquash = 0.18;

// A pending pill that cannot pulse is drawn this opaque.
constexpr qreal kPendingStillOpacity = 0.7;
// The pill under a running shimmer.
constexpr qreal kPendingShimmerOpacity = 0.85;
// Labels and icons of a disabled control.
constexpr qreal kDisabledContentOpacity = 0.4;
constexpr qreal kDisabledLabelOpacity = 0.65;

qreal Lerp(qreal from, qreal to, qreal t)
{
    return from + (to - from) * t;
}

} // namespace

SegmentedControl::SegmentedControl(QWidget *parent) : QWidget{parent}
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_TranslucentBackground);

    // Linear: the shape of the motion comes from the two edges' own curves.
    _slide.setDuration(kSlideDuration);
    _slide.setStartValue(0.0);
    _slide.setEndValue(1.0);
    connect(&_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _progress = value.toReal();
        update();
    });

    // While pending: a band of light sweeping across the pill, over and over.
    _pulseAnimation.setDuration(1100);
    _pulseAnimation.setLoopCount(-1);
    _pulseAnimation.setStartValue(0.0);
    _pulseAnimation.setEndValue(1.0);
    _pulseAnimation.setEasingCurve(QEasingCurve::InOutSine);
    connect(
        &_pulseAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            _shimmer = value.toReal();
            update();
        });

    _hoverAnimation.setDuration(Motion::kQuick);
    _hoverAnimation.setStartValue(0.0);
    _hoverAnimation.setEndValue(1.0);
    _hoverAnimation.setEasingCurve(Motion::Enter());
    connect(
        &_hoverAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            const qreal t = value.toReal();
            for (size_t i = 0; i < _hoverLevels.size(); ++i) {
                _hoverLevels[i] =
                    _hoverFrom[i] + (HoverTarget(static_cast<int>(i)) - _hoverFrom[i]) * t;
            }
            update();
        });

    _confirmAnimation.setDuration(520);
    _confirmAnimation.setStartValue(0.0);
    _confirmAnimation.setEndValue(1.0);
    connect(
        &_confirmAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            _confirm = value.toReal();
            update();
        });
    connect(&_confirmAnimation, &QVariantAnimation::finished, this, [this] {
        _confirmIndex.reset();
        _confirm = 0.0;
        update();
    });
}

qreal SegmentedControl::HoverTarget(int index) const
{
    return _hovered == index ? 1.0 : 0.0;
}

void SegmentedControl::SetHovered(std::optional<int> hovered)
{
    if (hovered == _hovered) {
        return;
    }
    _hovered = hovered;
    _hoverLevels.resize(_segments.size(), 0.0);
    _hoverAnimation.stop();
    if (!Motion::Enabled()) {
        for (size_t i = 0; i < _hoverLevels.size(); ++i) {
            _hoverLevels[i] = HoverTarget(static_cast<int>(i));
        }
        update();
        return;
    }
    _hoverFrom = _hoverLevels;
    _hoverAnimation.start();
}

void SegmentedControl::PlayConfirm(int index)
{
    if (index < 0 || index >= Count() || !Motion::Enabled() || !isVisible()) {
        return;
    }
    _confirmIndex = index;
    _confirm = 0.0;
    _confirmAnimation.stop();
    _confirmAnimation.start();
}

void SegmentedControl::AddSegment(Icon icon, const QString &text)
{
    _segments.push_back({icon, text});
    _hoverLevels.resize(_segments.size(), 0.0);
    update();
}

void SegmentedControl::SetSegmentText(int index, const QString &text)
{
    if (index >= 0 && index < Count()) {
        _segments[index].text = text;
        update();
    }
}

QRectF SegmentedControl::DropletRect(const QRectF &from, const QRectF &to, qreal progress)
{
    const qreal p = std::clamp(progress, 0.0, 1.0);
    if (p >= 1.0 || from == to) {
        return to;
    }

    static const QEasingCurve leadCurve = [] {
        QEasingCurve curve{QEasingCurve::OutBack};
        curve.setOvershoot(kLeadOvershoot);
        return curve;
    }();
    static const QEasingCurve trailCurve{QEasingCurve::InOutCubic};

    const qreal lead = leadCurve.valueForProgress(std::clamp(p / kLeadShare, 0.0, 1.0));
    const qreal trail =
        trailCurve.valueForProgress(std::clamp((p - kTrailDelay) / (1.0 - kTrailDelay), 0.0, 1.0));

    const bool forward = to.center().x() >= from.center().x();
    const qreal left = Lerp(from.left(), to.left(), forward ? trail : lead);
    const qreal right = Lerp(from.right(), to.right(), forward ? lead : trail);

    // Stretched thin like a drop pulled along, round again once it gathers.
    const qreal stretch = (std::max)(0.0, (right - left) / to.width() - 1.0);
    const qreal squash = (std::min)(stretch * kSquashPerStretch, kMaxSquash) * to.height();
    return QRectF{QPointF{left, to.top() + squash / 2}, QPointF{right, to.bottom() - squash / 2}};
}

void SegmentedControl::SetSelected(std::optional<int> index, bool animate)
{
    if (index.has_value() && (*index < 0 || *index >= Count())) {
        index.reset();
    }
    if (!index.has_value()) {
        _selected.reset();
        _slide.stop();
        update();
        return;
    }

    const QRectF target = SegmentRect(*index);
    // Already there or on the way: restarting would break the motion.
    if (_selected == index && _to == target) {
        return;
    }

    const bool appearing = !_selected.has_value();
    _selected = index;
    if (!animate || appearing || !isVisible() || !Motion::Enabled()) {
        _slide.stop();
        _from = _to = target;
        _progress = 1.0;
        update();
        return;
    }

    // Flows on from wherever the pill is right now, also mid-way through another move.
    _from = DropletRect(_from, _to, _progress);
    _to = target;
    _progress = 0.0;
    _slide.stop();
    _slide.start();
}

QRectF SegmentedControl::PillRect() const
{
    if (!_selected.has_value()) {
        return {};
    }
    if (_style == Style::Round) {
        return DropletRect(CircleRect(_from), CircleRect(_to), _progress);
    }
    QRectF pill = DropletRect(_from, _to, _progress)
                      .adjusted(kPillInset, kPillInset, -kPillInset, -kPillInset);
    // The overshoot never leaves the track.
    pill.setLeft((std::max)(pill.left(), kPillInset));
    pill.setRight((std::min)(pill.right(), width() - kPillInset));
    return pill;
}

void SegmentedControl::SetPending(bool pending)
{
    if (_pending == pending) {
        return;
    }
    _pending = pending;
    _pulseAnimation.stop();
    _shimmer = -1.0;
    // A pending pill is a little lighter; with motion a band of light also runs across it.
    _pulse = pending ? kPendingStillOpacity : 1.0;
    if (pending && Motion::Enabled()) {
        _pulse = kPendingShimmerOpacity;
        _pulseAnimation.start();
    }
    update();
}

void SegmentedControl::SetColors(const Colors &colors)
{
    _colors = colors;
    update();
}

void SegmentedControl::SetStyle(Style style)
{
    if (_style == style) {
        return;
    }
    _style = style;
    update();
}

QRectF SegmentedControl::CircleRect(const QRectF &segment) const
{
    return {
        segment.center().x() - kRoundSize / 2.0, 0.0, static_cast<qreal>(kRoundSize),
        static_cast<qreal>(kRoundSize)};
}

QRectF SegmentedControl::SegmentRect(int index) const
{
    const qreal segmentWidth =
        Count() > 0 ? static_cast<qreal>(width()) / Count() : static_cast<qreal>(width());
    return {index * segmentWidth, 0, segmentWidth, static_cast<qreal>(height())};
}

std::optional<int> SegmentedControl::SegmentAt(QPointF position) const
{
    for (int i = 0; i < Count(); ++i) {
        if (SegmentRect(i).contains(position)) {
            return i;
        }
    }
    return std::nullopt;
}

void SegmentedControl::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (_style == Style::Round) {
        PaintRound(painter);
        return;
    }
    // Disabled, the pill turns neutral instead of fading: a translucent accent over the track
    // mixes into a muddy colour of its own.
    const bool enabled = isEnabled();

    const qreal trackRadius = height() / 2.0;
    painter.setPen(Qt::NoPen);
    painter.setBrush(_colors.track);
    painter.drawRoundedRect(QRectF{rect()}, trackRadius, trackRadius);

    if (enabled) {
        for (int i = 0; i < Count() && i < static_cast<int>(_hoverLevels.size()); ++i) {
            if (_hoverLevels[i] <= 0.01 || i == _selected) {
                continue;
            }
            const QRectF hover =
                SegmentRect(i).adjusted(kPillInset, kPillInset, -kPillInset, -kPillInset);
            QColor color = _colors.hover;
            color.setAlphaF(color.alphaF() * _hoverLevels[i]);
            painter.setBrush(color);
            painter.drawRoundedRect(hover, hover.height() / 2, hover.height() / 2);
        }
    }

    const QRectF pill = PillRect();
    if (!pill.isNull()) {
        QColor color = enabled ? _colors.pill : _colors.hover;
        color.setAlphaF(color.alphaF() * _pulse);
        painter.setBrush(color);
        const qreal radius = pill.height() / 2;
        painter.drawRoundedRect(pill, radius, radius);

        if (enabled) {
            PaintShimmer(painter, pill, radius);
        }
    }

    QFont font = this->font();
    font.setPointSizeF(9.0);
    const QFontMetricsF metrics{font};
    const qreal contentHeight = kIconSize + 4 + metrics.height();

    for (int i = 0; i < Count(); ++i) {
        const QRectF rect = SegmentRect(i);
        // A segment reads as selected while the drop's middle is over it.
        const bool selected = !pill.isNull() && rect.contains(QPointF{pill.center().x(), 1});
        QColor color = selected && enabled ? _colors.selectedText : _colors.text;
        if (!enabled) {
            color.setAlphaF(color.alphaF() * kDisabledContentOpacity);
        }
        const qreal top = rect.top() + (rect.height() - contentHeight) / 2;

        PaintIcon(
            painter, _segments[i].icon,
            QRectF{rect.center().x() - kIconSize / 2, top, kIconSize, kIconSize}, color,
            _confirmIndex == i ? _confirm : 0.0);

        QFont labelFont = font;
        labelFont.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        painter.setFont(labelFont);
        painter.setPen(color);
        painter.drawText(
            QRectF{rect.left(), top + kIconSize + 4, rect.width(), metrics.height()},
            Qt::AlignHCenter | Qt::AlignTop, _segments[i].text);
    }
}

void SegmentedControl::PaintShimmer(QPainter &painter, const QRectF &pill, qreal radius) const
{
    if (_shimmer < 0.0) {
        return;
    }
    // A soft band of light crossing the pill from left to right.
    const qreal band = pill.width() * 0.6;
    const qreal x = pill.left() - band + (pill.width() + band) * _shimmer;
    QLinearGradient gradient{QPointF{x, 0}, QPointF{x + band, 0}};
    gradient.setColorAt(0.0, QColor{255, 255, 255, 0});
    gradient.setColorAt(0.5, QColor{255, 255, 255, 70});
    gradient.setColorAt(1.0, QColor{255, 255, 255, 0});
    QPainterPath shape;
    shape.addRoundedRect(pill, radius, radius);
    painter.fillPath(shape, gradient);
}

void SegmentedControl::PaintRound(QPainter &painter)
{
    const bool enabled = isEnabled();
    const QRectF pill = PillRect();

    painter.setPen(Qt::NoPen);
    for (int i = 0; i < Count(); ++i) {
        QColor fill = _colors.track;
        if (enabled && i < static_cast<int>(_hoverLevels.size()) && _hoverLevels[i] > 0.01) {
            const qreal t = _hoverLevels[i];
            fill = QColor::fromRgbF(
                Lerp(fill.redF(), _colors.hover.redF(), t),
                Lerp(fill.greenF(), _colors.hover.greenF(), t),
                Lerp(fill.blueF(), _colors.hover.blueF(), t), fill.alphaF());
        }
        painter.setBrush(fill);
        painter.drawEllipse(CircleRect(SegmentRect(i)));
    }

    if (!pill.isNull()) {
        QColor color = enabled ? _colors.pill : _colors.hover;
        color.setAlphaF(color.alphaF() * _pulse);
        painter.setBrush(color);
        const qreal radius = (std::min)(pill.width(), pill.height()) / 2;
        painter.drawRoundedRect(pill, radius, radius);
        if (enabled) {
            PaintShimmer(painter, pill, radius);
        }
    }

    QFont font = this->font();
    font.setPointSizeF(9.0);
    const QFontMetricsF metrics{font};

    for (int i = 0; i < Count(); ++i) {
        const QRectF segment = SegmentRect(i);
        const QRectF circle = CircleRect(segment);
        // A button reads as selected while the drop's middle is over it.
        const bool selected =
            !pill.isNull() && pill.center().x() >= circle.left() && pill.center().x() <= circle.right();
        QColor iconColor = selected && enabled ? _colors.selectedText : _colors.text;
        QColor labelColor = _colors.text;
        if (!enabled) {
            // The buttons fade; their names stay readable, to tell what will be there.
            iconColor.setAlphaF(iconColor.alphaF() * kDisabledContentOpacity);
            labelColor.setAlphaF(labelColor.alphaF() * kDisabledLabelOpacity);
        }

        PaintIcon(
            painter, _segments[i].icon,
            QRectF{
                circle.center().x() - kIconSize / 2, circle.center().y() - kIconSize / 2, kIconSize,
                kIconSize},
            iconColor, _confirmIndex == i ? _confirm : 0.0);

        QFont labelFont = font;
        labelFont.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        painter.setFont(labelFont);
        painter.setPen(labelColor);
        painter.drawText(
            QRectF{segment.left(), circle.bottom() + 6, segment.width(), metrics.height()},
            Qt::AlignHCenter | Qt::AlignTop, _segments[i].text);
    }
}

void SegmentedControl::PaintIcon(
    QPainter &painter, Icon icon, QRectF rect, const QColor &color, qreal confirm) const
{
    // Rises and settles once over the confirmation.
    const qreal swell = confirm > 0.0 ? std::sin(std::numbers::pi * confirm) : 0.0;
    painter.save();
    QPen pen{color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin};
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const QPointF c = rect.center();
    const qreal r = rect.width() / 2 - 1;

    switch (icon) {
    case Icon::NoiseCancelling: {
        // A sealed circle: a ring around a solid core. Confirmed, the core draws in and the ring
        // closes around it.
        painter.drawEllipse(c, r * (1.0 - 0.08 * swell), r * (1.0 - 0.08 * swell));
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        const qreal core = r * 0.5 * (1.0 - 0.4 * swell);
        painter.drawEllipse(c, core, core);
        break;
    }

    case Icon::Off: {
        painter.drawEllipse(c, r, r);
        // Confirmed, the stroke is drawn anew across the circle.
        static const QEasingCurve draw = Motion::Enter();
        const qreal reach = confirm > 0.0 ? draw.valueForProgress(confirm) : 1.0;
        const QPointF from{c.x() - r * 0.62, c.y() + r * 0.62};
        const QPointF to{c.x() + r * 0.62, c.y() - r * 0.62};
        painter.drawLine(from, from + (to - from) * reach);
        break;
    }

    case Icon::Transparency: {
        // A core with sound passing through on both sides.
        painter.setBrush(color);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(c, r * 0.32, r * 0.32);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(pen);
        for (const qreal radius : {r * 0.68, r * 1.02}) {
            const QRectF arc{c.x() - radius, c.y() - radius, radius * 2, radius * 2};
            painter.drawArc(arc, -45 * 16, 90 * 16);
            painter.drawArc(arc, 135 * 16, 90 * 16);
        }
        if (confirm > 0.0) {
            // Confirmed, a ripple of sound runs out past the arcs and fades.
            const qreal radius = r * (1.02 + 0.7 * confirm);
            QColor ripple = color;
            ripple.setAlphaF(color.alphaF() * (1.0 - confirm));
            painter.setPen(QPen{ripple, 1.6, Qt::SolidLine, Qt::RoundCap});
            const QRectF arc{c.x() - radius, c.y() - radius, radius * 2, radius * 2};
            painter.drawArc(arc, -45 * 16, 90 * 16);
            painter.drawArc(arc, 135 * 16, 90 * 16);
        }
        break;
    }
    }
    painter.restore();
}

void SegmentedControl::mouseMoveEvent(QMouseEvent *event)
{
    SetHovered(SegmentAt(event->position()));
    QWidget::mouseMoveEvent(event);
}

void SegmentedControl::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && isEnabled()) {
        if (const auto index = SegmentAt(event->position())) {
            emit SegmentClicked(*index);
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void SegmentedControl::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (_selected.has_value()) {
        _slide.stop();
        _from = _to = SegmentRect(*_selected);
        _progress = 1.0;
    }
}

void SegmentedControl::leaveEvent(QEvent *event)
{
    SetHovered(std::nullopt);
    QWidget::leaveEvent(event);
}

void SegmentedControl::hideEvent(QHideEvent *event)
{
    // The mouse never "leaves" a window that closes under it.
    _hoverAnimation.stop();
    _hovered.reset();
    std::fill(_hoverLevels.begin(), _hoverLevels.end(), 0.0);
    QWidget::hideEvent(event);
}

void SegmentedControl::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::EnabledChange) {
        setCursor(isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::changeEvent(event);
}

} // namespace Gui::Widget
