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

#include "../WatchPresentation.h"

namespace Gui::Widget {

// The content of the popup's watch module, drawn like the phone's (`PhoneRow`): a watch glyph
// with a connection dot, the name over "Connected · 80%", and the latest heart rate on the right.
class WatchRow : public QWidget
{
    Q_OBJECT

public:
    explicit WatchRow(QWidget *parent = nullptr);

    void SetPresentation(const WatchRowPresentation &presentation);
    const WatchRowPresentation &Presentation() const
    {
        return _presentation;
    }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    WatchRowPresentation _presentation;
};

} // namespace Gui::Widget
