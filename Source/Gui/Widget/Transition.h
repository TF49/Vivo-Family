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

#pragma once

#include <QGraphicsOpacityEffect>
#include <QPointer>
#include <QPropertyAnimation>
#include <QWidget>

namespace Gui::Widget {

// Fades a widget in and out and glides it to new positions instead of letting it pop.
class Transition : public QObject
{
    Q_OBJECT

public:
    static constexpr int kFadeDuration = 200;
    static constexpr int kMoveDuration = 320;

    explicit Transition(QWidget *target);

    // Shows or hides the widget; hiding fades out first.
    void SetShown(bool shown, bool animate);
    // Moves the widget; a widget that is hidden or not yet laid out just jumps there.
    void MoveTo(QPoint position, bool animate);
    // Fades the content in again, for a change of what the widget says.
    void Refresh(bool animate);
    // Appearing and refreshed content also rises this far into place, like a line of text
    // replaced on iOS. Zero (the default) only fades.
    void SetRise(int pixels)
    {
        _rise = pixels;
    }

    bool IsShown() const
    {
        return _shown;
    }

private:
    QPointer<QWidget> _target;
    QGraphicsOpacityEffect *_effect;
    QPropertyAnimation _fade;
    QPropertyAnimation _move;
    bool _shown{true};
    int _rise{0};

    // Where the widget rests, also while it glides there.
    QPoint RestPosition() const;
    void RiseIntoPlace();
};

} // namespace Gui::Widget
