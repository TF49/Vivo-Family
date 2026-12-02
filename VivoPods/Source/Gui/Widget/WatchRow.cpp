//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "WatchRow.h"

#include <QPainter>
#include <QStringList>

#include "../Theme.h"
#include "PhoneRow.h"

namespace Gui::Widget {

namespace {

using DeviceRowPainting::kInset;

// The face; the straps add to its height above and below.
constexpr QSizeF kFaceSize{17, 19};
constexpr qreal kStrapWidth = 9;
constexpr qreal kStrapLength = 5;

} // namespace

WatchRow::WatchRow(QWidget *parent) : QWidget{parent}
{
    setAttribute(Qt::WA_TranslucentBackground);
}

void WatchRow::SetPresentation(const WatchRowPresentation &presentation)
{
    if (presentation == _presentation) {
        return;
    }
    _presentation = presentation;
    QStringList lines{presentation.name, presentation.detail};
    if (!presentation.heartRate.isEmpty()) {
        lines.append(presentation.heartRate);
    }
    setToolTip(lines.join('\n'));
    update();
}

void WatchRow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (!_presentation.visible) {
        return;
    }

    const auto &colors = Theme::Manager::Instance().Colors();
    const qreal centerY = height() / 2.0;

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    // The watch, centred where the phone's glyph is, with a dot telling whether it is connected.
    const QRectF face{QPointF{kInset - 0.5, centerY - kFaceSize.height() / 2}, kFaceSize};
    const auto glyphColor = _presentation.connected ? colors.mainText : colors.mainTextSecondary;
    painter.setPen(Qt::NoPen);
    painter.setBrush(glyphColor);
    for (const qreal top : {face.top() - kStrapLength, face.bottom() - 1}) {
        painter.drawRoundedRect(
            QRectF{face.center().x() - kStrapWidth / 2, top, kStrapWidth, kStrapLength + 1}, 1.5,
            1.5);
    }
    painter.setPen(QPen{glyphColor, 1.6});
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(face.adjusted(0.8, 0.8, -0.8, -0.8), 5, 5);

    DeviceRowPainting::PaintConnectionDot(
        painter, QPointF{face.right() - 1, face.bottom() - 1}, _presentation.connected);

    // The heart rate on the right, the heart in red.
    qreal textRight = width() - kInset;
    if (!_presentation.heartRate.isEmpty()) {
        auto font = this->font();
        font.setPointSizeF(9.0);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics{font};

        QString heart, reading = _presentation.heartRate;
        if (reading.startsWith(kHeartSymbol)) {
            heart = reading.left(1);
            reading = reading.mid(1);
        }
        const qreal readingWidth = metrics.horizontalAdvance(reading);
        const qreal heartWidth = heart.isEmpty() ? 0.0 : metrics.horizontalAdvance(heart);
        const qreal readingLeft = width() - kInset - readingWidth;
        const QRectF line{0, centerY - 10, 0, 20};

        painter.setFont(font);
        painter.setPen(colors.mainText);
        painter.drawText(
            QRectF{readingLeft, line.top(), readingWidth, line.height()},
            Qt::AlignLeft | Qt::AlignVCenter, reading);
        if (heartWidth > 0.0) {
            painter.setPen(colors.dark ? QColor{"#FF375F"} : QColor{"#E0244A"});
            painter.drawText(
                QRectF{readingLeft - heartWidth, line.top(), heartWidth, line.height()},
                Qt::AlignLeft | Qt::AlignVCenter, heart);
        }
        textRight = readingLeft - heartWidth - 12;
    }

    DeviceRowPainting::PaintNameAndDetail(
        painter, *this, textRight, _presentation.name, _presentation.detail);
}

} // namespace Gui::Widget
