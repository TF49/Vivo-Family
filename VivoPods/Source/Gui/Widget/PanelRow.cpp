//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "PanelRow.h"

#include <QPainter>
#include <QPainterPath>

#include "ToggleSwitch.h"
#include "../Motion.h"
#include "../Theme.h"

namespace Gui::Widget {

namespace {

constexpr int kSideInset = 6;
constexpr int kPadding = 10;
constexpr qreal kGlyphCircle = 28;
constexpr int kGlyphRowHeight = 46;
constexpr int kPlainRowHeight = 34;

QColor WithAlpha(QColor color, qreal alpha)
{
    color.setAlphaF(alpha);
    return color;
}

} // namespace

PanelRow::PanelRow(QWidget *parent) : QAbstractButton{parent}
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::NoFocus);

    _hoverAnimation.setDuration(Motion::kQuick);
    _hoverAnimation.setEasingCurve(Motion::Enter());
    connect(&_hoverAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        _hover = v.toReal();
        update();
    });
    connect(this, &QAbstractButton::clicked, this, [this] {
        if (_switch != nullptr) {
            _switch->toggle();
        }
    });
}

void PanelRow::SetGlyph(Glyph glyph)
{
    _glyph = glyph;
    updateGeometry();
    update();
}

void PanelRow::SetLit(bool lit)
{
    _lit = lit;
    update();
}

void PanelRow::SetTitle(const QString &title)
{
    _title = title;
    setAccessibleName(title);
    update();
}

void PanelRow::SetDetail(const QString &detail)
{
    _detail = detail;
    updateGeometry();
    update();
}

void PanelRow::SetTrailing(const QString &trailing)
{
    _trailing = trailing;
    update();
}

void PanelRow::SetCheckMark(bool checked)
{
    _checkMark = checked;
    update();
}

void PanelRow::SetChevron(std::optional<bool> expanded)
{
    _chevron = expanded;
    update();
}

void PanelRow::SetIndent(int indent)
{
    _indent = indent;
    update();
}

void PanelRow::SetSwitch(bool checked)
{
    if (_switch == nullptr) {
        _switch = new ToggleSwitch{this};
        _switch->setFocusPolicy(Qt::NoFocus);
        connect(_switch, &QCheckBox::toggled, this, &PanelRow::Toggled);
    }
    const QSignalBlocker blocker{_switch};
    _switch->setChecked(checked);
    resizeEvent(nullptr);
}

QSize PanelRow::sizeHint() const
{
    const bool tall = _glyph != Glyph::None || !_detail.isEmpty();
    return {200, tall ? kGlyphRowHeight : kPlainRowHeight};
}

void PanelRow::resizeEvent(QResizeEvent *event)
{
    if (event != nullptr) {
        QAbstractButton::resizeEvent(event);
    }
    if (_switch != nullptr) {
        const QSize size = _switch->sizeHint();
        _switch->setGeometry(
            width() - kSideInset - kPadding - size.width(), (height() - size.height()) / 2,
            size.width(), size.height());
    }
}

void PanelRow::enterEvent(QEnterEvent *event)
{
    AnimateHover(1.0);
    QAbstractButton::enterEvent(event);
}

void PanelRow::leaveEvent(QEvent *event)
{
    AnimateHover(0.0);
    QAbstractButton::leaveEvent(event);
}

void PanelRow::hideEvent(QHideEvent *event)
{
    // A panel that closes under the mouse never sends a leave.
    _hoverAnimation.stop();
    _hover = 0.0;
    QAbstractButton::hideEvent(event);
}

void PanelRow::AnimateHover(qreal to)
{
    if (!isEnabled()) {
        to = 0.0;
    }
    _hoverAnimation.stop();
    if (!Motion::Enabled()) {
        _hover = to;
        update();
        return;
    }
    _hoverAnimation.setStartValue(_hover);
    _hoverAnimation.setEndValue(to);
    _hoverAnimation.start();
}

void PanelRow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    const auto &colors = Theme::Manager::Instance().Colors();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal opacity = isEnabled() ? 1.0 : 0.45;

    if (_hover > 0.0) {
        const QColor hover = colors.dark ? colors.mainSurface.lighter(190)
                                         : colors.mainSurface.darker(108);
        painter.setPen(Qt::NoPen);
        painter.setBrush(WithAlpha(hover, _hover));
        painter.drawRoundedRect(QRectF{rect()}.adjusted(kSideInset, 1, -kSideInset, -1), 8, 8);
    }
    painter.setOpacity(opacity);

    qreal left = kSideInset + kPadding + _indent;
    if (_glyph != Glyph::None) {
        const QRectF circle{left, (height() - kGlyphCircle) / 2, kGlyphCircle, kGlyphCircle};
        PaintGlyph(painter, circle);
        left = circle.right() + 10;
    }

    // Right side, from the edge inwards.
    qreal right = width() - kSideInset - kPadding;
    if (_switch != nullptr) {
        right = _switch->geometry().left() - 8;
    }
    if (_chevron.has_value()) {
        const QPointF c{right - 4, height() / 2.0};
        painter.setPen(QPen{colors.mainTextSecondary, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin});
        QPainterPath chevron;
        if (*_chevron) {
            chevron.moveTo(c + QPointF{-4, -2});
            chevron.lineTo(c + QPointF{0, 2});
            chevron.lineTo(c + QPointF{4, -2});
        }
        else {
            chevron.moveTo(c + QPointF{-2, -4});
            chevron.lineTo(c + QPointF{2, 0});
            chevron.lineTo(c + QPointF{-2, 4});
        }
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(chevron);
        right -= 18;
    }
    if (_checkMark) {
        const QPointF c{right - 6, height() / 2.0};
        painter.setPen(QPen{colors.accent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin});
        QPainterPath check;
        check.moveTo(c + QPointF{-5, 0});
        check.lineTo(c + QPointF{-1.5, 3.5});
        check.lineTo(c + QPointF{5, -4});
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(check);
        right -= 20;
    }
    if (!_trailing.isEmpty()) {
        auto font = this->font();
        font.setPointSizeF(9.0);
        const QFontMetricsF metrics{font};
        const qreal width = metrics.horizontalAdvance(_trailing);
        painter.setFont(font);
        painter.setPen(colors.mainTextSecondary);
        painter.drawText(
            QRectF{right - width, 0, width, static_cast<qreal>(height())},
            Qt::AlignRight | Qt::AlignVCenter, _trailing);
        right -= width + 10;
    }

    const qreal textWidth = (std::max)(right - left, 10.0);
    auto titleFont = this->font();
    titleFont.setPointSizeF(9.5);
    if (_glyph != Glyph::None) {
        titleFont.setWeight(QFont::DemiBold);
    }
    if (_detail.isEmpty()) {
        painter.setFont(titleFont);
        painter.setPen(colors.mainText);
        painter.drawText(
            QRectF{left, 0, textWidth, static_cast<qreal>(height())},
            Qt::AlignLeft | Qt::AlignVCenter,
            QFontMetricsF{titleFont}.elidedText(_title, Qt::ElideRight, textWidth));
        return;
    }

    const qreal middle = height() / 2.0;
    painter.setFont(titleFont);
    painter.setPen(colors.mainText);
    painter.drawText(
        QRectF{left, middle - 19, textWidth, 19}, Qt::AlignLeft | Qt::AlignBottom,
        QFontMetricsF{titleFont}.elidedText(_title, Qt::ElideRight, textWidth));
    auto detailFont = this->font();
    detailFont.setPointSizeF(8.5);
    painter.setFont(detailFont);
    painter.setPen(colors.mainTextSecondary);
    painter.drawText(
        QRectF{left, middle + 1, textWidth, 17}, Qt::AlignLeft | Qt::AlignTop,
        QFontMetricsF{detailFont}.elidedText(_detail, Qt::ElideRight, textWidth));
}

void PanelRow::PaintGlyph(QPainter &painter, const QRectF &circle) const
{
    const auto &colors = Theme::Manager::Instance().Colors();
    const QColor fill = _lit ? colors.accent
                        : colors.dark ? colors.mainSurface.lighter(220)
                                      : colors.mainSurface.darker(110);
    const QColor ink = _lit ? colors.accentText : colors.mainText;

    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawEllipse(circle);

    const QPointF c = circle.center();
    switch (_glyph) {
    case Glyph::Earbuds: {
        // Two buds side by side, stems down.
        painter.setBrush(ink);
        for (const qreal side : {-1.0, 1.0}) {
            const QPointF head{c.x() + side * 4.2, c.y() - 3};
            painter.drawEllipse(head, 3.4, 3.4);
            const QRectF stem{
                head.x() + (side < 0 ? 0.6 : -2.6), head.y(), 2.0, 9.0};
            painter.drawRoundedRect(stem, 1.0, 1.0);
        }
        break;
    }
    case Glyph::Phone: {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen{ink, 1.5});
        painter.drawRoundedRect(QRectF{c.x() - 4.5, c.y() - 7.5, 9, 15}, 2.2, 2.2);
        painter.setPen(QPen{ink, 1.2, Qt::SolidLine, Qt::RoundCap});
        painter.drawLine(QPointF{c.x() - 1.2, c.y() - 5}, QPointF{c.x() + 1.2, c.y() - 5});
        break;
    }
    case Glyph::Watch: {
        // A rounded face with the straps above and below it.
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        painter.drawRoundedRect(QRectF{c.x() - 3, c.y() - 8, 6, 4}, 1.2, 1.2);
        painter.drawRoundedRect(QRectF{c.x() - 3, c.y() + 4, 6, 4}, 1.2, 1.2);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen{ink, 1.5});
        painter.drawRoundedRect(QRectF{c.x() - 5, c.y() - 5, 10, 10}, 3, 3);
        break;
    }
    case Glyph::Add: {
        painter.setPen(QPen{ink, 1.8, Qt::SolidLine, Qt::RoundCap});
        painter.drawLine(QPointF{c.x() - 5, c.y()}, QPointF{c.x() + 5, c.y()});
        painter.drawLine(QPointF{c.x(), c.y() - 5}, QPointF{c.x(), c.y() + 5});
        break;
    }
    case Glyph::None:
        break;
    }
    painter.restore();
}

} // namespace Gui::Widget
