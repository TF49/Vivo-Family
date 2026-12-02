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

#include <QCheckBox>
#include <QVariantAnimation>

namespace Gui::Widget {

// A check box drawn as an on/off switch, the control for settings that apply at once. The knob
// slides across and the track fills with the accent colour; it keeps the whole QCheckBox API,
// so `.ui` files promote plain check boxes to it.
class ToggleSwitch : public QCheckBox
{
    Q_OBJECT

public:
    static constexpr QSize kTrackSize{40, 22};

    explicit ToggleSwitch(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // Where the knob is right now, 0 off to 1 on. For tests.
    qreal Position() const
    {
        return _position;
    }
    bool IsSliding() const
    {
        return _slide.state() == QAbstractAnimation::Running;
    }

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &position) const override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    qreal _position{0.0};
    qreal _hover{0.0};
    bool _keyboardFocus{false};
    QVariantAnimation _slide;
    QVariantAnimation _hoverAnimation;

    void SlideTo(bool checked);
    QRectF TrackRect() const;
};

} // namespace Gui::Widget
