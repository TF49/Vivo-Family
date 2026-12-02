//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <QWidget>

#include "../PhonePresentation.h"

class QPainter;

namespace Gui::Widget {

// What the device rows of the popup (phone, watch) share: a glyph on the left with a dot telling
// whether the device is connected, the name over a detail line, and something on the right.
namespace DeviceRowPainting {

constexpr qreal kInset = 16;
// Where the name and the detail begin, right of the glyph.
constexpr qreal kTextLeft = kInset + 30;

// The dot on the glyph's bottom-right corner: green while connected.
void PaintConnectionDot(QPainter &painter, const QPointF &center, bool connected);
// The name over the detail, from `kTextLeft` up to `textRight`, centred on the row.
void PaintNameAndDetail(
    QPainter &painter, const QWidget &row, qreal textRight, const QString &name,
    const QString &detail);

} // namespace DeviceRowPainting

// The content of the popup's phone module: a phone glyph with a connection dot, the name over
// "Connected · carrier", and the signal bars with the network on the right. The module's card
// is drawn by the popup underneath.
class PhoneRow : public QWidget
{
    Q_OBJECT

public:
    explicit PhoneRow(QWidget *parent = nullptr);

    void SetPresentation(const PhoneRowPresentation &presentation);
    const PhoneRowPresentation &Presentation() const
    {
        return _presentation;
    }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    PhoneRowPresentation _presentation;
};

} // namespace Gui::Widget
