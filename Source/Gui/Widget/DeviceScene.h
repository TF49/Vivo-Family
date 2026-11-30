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

#include <optional>

#include <QPointer>
#include <QSvgRenderer>

#include "../../Core/Base.h"
#include <QImage>
#include <QVariantAnimation>
#include <QWidget>

namespace Gui::Widget {

// The earbuds and their charging case, drawn the way they are: an earbud in the case sits in its
// slot, one taken out stands beside the case, and one held in the hand (neither worn nor in the
// case) is drawn faded. Changes are animated, so putting an earbud back slides it into the case.
//
// The case carries its status light, drawn here rather than in the artwork so it can go dark and
// flash: the case settles with a blink when an earbud drops in and lights up when the earbuds
// wake. While no earbuds are connected the scene is "dormant": drained of colour, dimmed, its
// light off, floating gently while it waits.
class DeviceScene : public QWidget
{
    Q_OBJECT

public:
    struct Placement {
        bool leftInCase{false}, rightInCase{false};
        bool leftInEar{false}, rightInEar{false};

        bool operator==(const Placement &) const = default;
    };

    static constexpr QSize kSize{280, 120};
    static constexpr int kMoveDuration = 560;

    explicit DeviceScene(QWidget *parent = nullptr);

    void SetPlacement(const Placement &placement, bool animate);
    // Draws the earbuds in `color`, fading over from the old colour when `animate`.
    void SetColor(Core::Buds::DeviceColor color, bool animate);
    // Drains the scene while no earbuds are connected; waking it up lights the case up.
    void SetDormant(bool dormant, bool animate);
    bool IsDormant() const
    {
        return _dormantTarget;
    }
    // 0 awake, 1 fully dormant. For tests.
    qreal Dormancy() const
    {
        return _dormant;
    }
    // How bright the status light is right now (0 off, above 1 while it flashes). For tests.
    qreal LightLevel() const;
    bool IsFloating() const
    {
        return _floatAnimation.state() == QAbstractAnimation::Running;
    }
    Core::Buds::DeviceColor GetColor() const
    {
        return _color;
    }
    // Where the artwork of `color` lives in the resources.
    static QString ArtworkDirectory(Core::Buds::DeviceColor color);
    const Placement &GetPlacement() const
    {
        return _placement;
    }

    // How far each earbud is on its way into the case (0 out, 1 in). For tests.
    qreal LeftInCase() const
    {
        return _left.inCase;
    }
    qreal RightInCase() const
    {
        return _right.inCase;
    }
    bool IsAnimating() const
    {
        return _animation.state() == QAbstractAnimation::Running;
    }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct BudAnimation {
        qreal inCase{0.0};  // 0 standing out, 1 in its slot
        qreal opacity{1.0}; // faded while held in the hand

        bool operator==(const BudAnimation &) const = default;
    };

    QSvgRenderer _bud{this};
    QSvgRenderer _caseBack{this};
    QSvgRenderer _caseFront{this};
    Core::Buds::DeviceColor _color{Core::Buds::DeviceColor::White};
    // The scene in the previous colour, fading out over the new one.
    QPixmap _previousColor;
    qreal _colorFade{0.0};
    QVariantAnimation _colorAnimation;

    Placement _placement;
    BudAnimation _left, _right;
    BudAnimation _leftFrom, _rightFrom, _leftTo, _rightTo;
    QVariantAnimation _animation;

    // Dormancy, eased between awake (0) and dormant (1).
    bool _dormantTarget{false};
    qreal _dormant{0.0};
    QVariantAnimation _dormantAnimation;
    // The dormant picture, kept while nothing but the float changes.
    QImage _dormantCache;
    bool _dormantCacheValid{false};
    // The case squashing as an earbud lands in it (0 to 1 and back over the run).
    qreal _settle{0.0};
    QVariantAnimation _settleAnimation;
    // The case growing back to size as it wakes, eased with an overshoot.
    qreal _wake{1.0};
    QVariantAnimation _wakeAnimation;
    // Extra glow of the status light.
    qreal _flash{0.0};
    // The vertical drift while dormant.
    qreal _float{0.0};
    QVariantAnimation _floatAnimation;

    static BudAnimation TargetOf(bool inCase, bool inEar);
    void PaintScene(QPainter &painter);
    void PaintLight(QPainter &painter, const QRectF &caseRect);
    void Invalidate();
    void UpdateFloating();
    QRectF CaseRect() const;
    qreal OutCenterX(bool right) const;
    void PaintBud(QPainter &painter, bool right, const BudAnimation &bud);
};

} // namespace Gui::Widget
