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

#include <QAbstractButton>
#include <QVariantAnimation>

namespace Gui::Widget {

// The round, painted close button of the popups, coloured by the current theme. Being a button,
// it fires `clicked` only for a release inside it and is announced as a button.
//
class CloseButton : public QAbstractButton
{
    Q_OBJECT

public:
    static constexpr int kSize = 24;

    explicit CloseButton(QWidget *parent = nullptr);

    // How hovered it looks right now, 0 to 1. For tests.
    qreal HoverLevel() const
    {
        return _hover;
    }

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    // A hidden window gets no leave event: drop the hover so it does not greet the next opening.
    void hideEvent(QHideEvent *event) override;

private:
    // 0 at rest, 1 fully hovered / pressed; eased between so the button never snaps.
    qreal _hover{0.0}, _press{0.0};
    QVariantAnimation _hoverAnimation, _pressAnimation;

    void Animate(QVariantAnimation &animation, qreal &value, qreal to);
};

} // namespace Gui::Widget
