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
#include <vector>

#include <QColor>
#include <QVariantAnimation>
#include <QWidget>

namespace Gui::Widget {

// A row of options with an icon over a label each. The selected one sits on a pill that flows to
// a new selection like a drop of water: its leading edge runs ahead and overshoots a little, the
// trailing edge follows, so the pill stretches thin on the way and gathers back into a round
// capsule when it arrives. While a change is pending the pill pulses.
class SegmentedControl : public QWidget
{
    Q_OBJECT

public:
    enum class Icon { NoiseCancelling, Off, Transparency };

    // `Pill`: a track with a pill sliding along it. `Round`: a row of round buttons with their
    // labels underneath, as in Control Center; the selection flows between them as a drop.
    enum class Style { Pill, Round };

    // With `Round`, `track` fills the buttons and `hover` is what they turn under the mouse.
    struct Colors {
        QColor track, pill, text, selectedText, hover;
    };

    static constexpr int kSlideDuration = 480;
    // A round button's diameter.
    static constexpr int kRoundSize = 44;

    explicit SegmentedControl(QWidget *parent = nullptr);

    void SetStyle(Style style);
    Style GetStyle() const
    {
        return _style;
    }

    void AddSegment(Icon icon, const QString &text);
    void SetSegmentText(int index, const QString &text);
    int Count() const
    {
        return static_cast<int>(_segments.size());
    }

    // Moves the pill to `index`, or hides it for no selection.
    void SetSelected(std::optional<int> index, bool animate = true);
    std::optional<int> Selected() const
    {
        return _selected;
    }

    void SetPending(bool pending);
    void SetColors(const Colors &colors);
    // Plays the icon of `index` once to mark a confirmed switch: noise cancelling seals in,
    // transparency sends out a ripple, off draws its stroke.
    void PlayConfirm(int index);
    bool IsConfirming() const
    {
        return _confirmAnimation.state() == QAbstractAnimation::Running;
    }

    // The pill as it is drawn right now. For tests.
    QRectF PillRect() const;
    bool IsSliding() const
    {
        return _slide.state() == QAbstractAnimation::Running;
    }

    // The pill `progress` (0 to 1) of the way from `from` to `to`, both segment rectangles.
    static QRectF DropletRect(const QRectF &from, const QRectF &to, qreal progress);

Q_SIGNALS:
    void SegmentClicked(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct Segment {
        Icon icon;
        QString text;
    };

    Style _style{Style::Pill};
    std::vector<Segment> _segments;
    std::optional<int> _selected;
    std::optional<int> _hovered;
    // The pill flows from `_from` to `_to` (segment rectangles) as `_progress` runs to 1.
    QRectF _from, _to;
    qreal _progress{1.0};
    qreal _pulse{1.0};
    // While pending, a band of light runs across the pill; its place from 0 to 1.
    qreal _shimmer{-1.0};
    bool _pending{false};
    // How hovered each segment looks, eased from `_hoverFrom` towards the segment under the mouse.
    std::vector<qreal> _hoverLevels, _hoverFrom;
    QVariantAnimation _hoverAnimation;
    std::optional<int> _confirmIndex;
    qreal _confirm{0.0};
    QVariantAnimation _confirmAnimation;
    Colors _colors{
        QColor{"#2C2C2E"}, QColor{"#0A84FF"}, QColor{"#FFFFFF"}, QColor{"#FFFFFF"},
        QColor{"#3A3A3C"}};
    QVariantAnimation _slide;
    QVariantAnimation _pulseAnimation;

    void SetHovered(std::optional<int> hovered);
    qreal HoverTarget(int index) const;

    QRectF SegmentRect(int index) const;
    // The round button at the top of a segment's column.
    QRectF CircleRect(const QRectF &segment) const;
    void PaintRound(QPainter &painter);
    void PaintShimmer(QPainter &painter, const QRectF &pill, qreal radius) const;
    std::optional<int> SegmentAt(QPointF position) const;
    // `confirm` runs from 0 to 1 while the icon plays its confirmation, and is 0 otherwise.
    void
    PaintIcon(QPainter &painter, Icon icon, QRectF rect, const QColor &color, qreal confirm) const;
};

} // namespace Gui::Widget
