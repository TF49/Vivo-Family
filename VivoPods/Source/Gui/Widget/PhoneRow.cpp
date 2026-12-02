//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "PhoneRow.h"

#include <QPainter>

#include "../Theme.h"

namespace Gui::Widget {

namespace {

using DeviceRowPainting::kInset;
using DeviceRowPainting::kTextLeft;

constexpr QSizeF kGlyphSize{16, 26};
constexpr int kBars = 4;
constexpr qreal kBarWidth = 3;
constexpr qreal kBarGap = 2;
constexpr qreal kBarStep = 3;

QColor WithAlpha(QColor color, qreal alpha)
{
    color.setAlphaF(alpha);
    return color;
}

} // namespace

void DeviceRowPainting::PaintConnectionDot(QPainter &painter, const QPointF &center, bool connected)
{
    const auto &colors = Theme::Manager::Instance().Colors();
    const QColor green = colors.dark ? QColor{"#30D158"} : QColor{"#248A3D"};
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(connected ? green : WithAlpha(colors.mainTextSecondary, 0.7));
    painter.drawEllipse(center, 4, 4);
    painter.restore();
}

void DeviceRowPainting::PaintNameAndDetail(
    QPainter &painter, const QWidget &row, qreal textRight, const QString &name,
    const QString &detail)
{
    const auto &colors = Theme::Manager::Instance().Colors();
    const qreal centerY = row.height() / 2.0;
    const qreal textWidth = (std::max)(textRight - kTextLeft, 20.0);

    painter.save();
    auto nameFont = row.font();
    nameFont.setPointSizeF(10);
    nameFont.setWeight(QFont::DemiBold);
    painter.setFont(nameFont);
    painter.setPen(colors.mainText);
    painter.drawText(
        QRectF{kTextLeft, centerY - 20, textWidth, 20}, Qt::AlignLeft | Qt::AlignVCenter,
        QFontMetricsF{nameFont}.elidedText(name, Qt::ElideRight, textWidth));

    auto detailFont = row.font();
    detailFont.setPointSizeF(8.5);
    painter.setFont(detailFont);
    painter.setPen(colors.mainTextSecondary);
    painter.drawText(
        QRectF{kTextLeft, centerY + 1, textWidth, 18}, Qt::AlignLeft | Qt::AlignVCenter,
        QFontMetricsF{detailFont}.elidedText(detail, Qt::ElideRight, textWidth));
    painter.restore();
}

PhoneRow::PhoneRow(QWidget *parent) : QWidget{parent}
{
    setAttribute(Qt::WA_TranslucentBackground);
}

void PhoneRow::SetPresentation(const PhoneRowPresentation &presentation)
{
    if (presentation == _presentation) {
        return;
    }
    _presentation = presentation;
    setToolTip(presentation.name + "\n" + presentation.detail);
    update();
}

void PhoneRow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (!_presentation.visible) {
        return;
    }

    const auto &colors = Theme::Manager::Instance().Colors();
    const qreal centerY = height() / 2.0;

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    // The phone, with a dot telling whether it is connected.
    const QRectF glyph{QPointF{kInset, centerY - kGlyphSize.height() / 2}, kGlyphSize};
    const auto glyphColor = _presentation.connected ? colors.mainText : colors.mainTextSecondary;
    painter.setPen(QPen{glyphColor, 1.6});
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(glyph.adjusted(0.8, 0.8, -0.8, -0.8), 4, 4);
    painter.setPen(QPen{glyphColor, 1.4, Qt::SolidLine, Qt::RoundCap});
    painter.drawLine(
        QPointF{glyph.center().x() - 2.5, glyph.top() + 4},
        QPointF{glyph.center().x() + 2.5, glyph.top() + 4});

    DeviceRowPainting::PaintConnectionDot(
        painter, QPointF{glyph.right() - 1, glyph.bottom() - 1}, _presentation.connected);

    // Signal bars with the network after them, like the iPhone's status bar.
    qreal textRight = width() - kInset;
    if (_presentation.connected && _presentation.signal.has_value()) {
        auto font = this->font();
        font.setPointSizeF(9.0);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics{font};
        const qreal networkWidth =
            _presentation.network.isEmpty() ? 0.0 : metrics.horizontalAdvance(_presentation.network);
        const qreal barsWidth = kBars * kBarWidth + (kBars - 1) * kBarGap;
        const qreal barsLeft =
            width() - kInset - networkWidth - (networkWidth > 0.0 ? 5.0 : 0.0) - barsWidth;
        const qreal baseline = centerY + 6;
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < kBars; ++i) {
            const qreal barHeight = 4 + i * kBarStep;
            const bool lit = i < *_presentation.signal;
            painter.setBrush(lit ? colors.mainText : WithAlpha(colors.mainTextSecondary, 0.35));
            painter.drawRoundedRect(
                QRectF{barsLeft + i * (kBarWidth + kBarGap), baseline - barHeight, kBarWidth, barHeight},
                1, 1);
        }
        if (networkWidth > 0.0) {
            painter.setFont(font);
            painter.setPen(colors.mainText);
            painter.drawText(
                QRectF{width() - kInset - networkWidth, centerY - 10, networkWidth, 20},
                Qt::AlignRight | Qt::AlignVCenter, _presentation.network);
        }
        textRight = barsLeft - 12;
    }

    // Name over how it is connected.
    DeviceRowPainting::PaintNameAndDetail(
        painter, *this, textRight, _presentation.name, _presentation.detail);
}

} // namespace Gui::Widget
