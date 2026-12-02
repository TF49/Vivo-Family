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

namespace Gui::Widget {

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
