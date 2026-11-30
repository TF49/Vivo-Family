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

#include <functional>

#include <QList>

#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

namespace Gui::Widget {

// Plays the popup opening and closing like the floating card a phone shows when the case opens:
// a small capsule near the bottom grows into the card while its content fades in, and shrinks
// back when it closes. It draws a snapshot of the card in a window of its own, so the real popup
// only appears once the card is complete and is never animated itself.
class PopupReveal : public QWidget
{
    Q_OBJECT

public:
    static constexpr int kExpandDuration = 460;
    static constexpr int kCollapseDuration = 240;

    PopupReveal();

    // Plays over `geometry` (the popup's own, in screen coordinates). `done` runs at the end,
    // unless another `Play` or `Stop` came first.
    void Play(
        const QPixmap &snapshot, const QRect &geometry, qreal cornerRadius, bool expand,
        std::function<void()> done);
    void Stop();
    bool IsPlaying() const;
    bool IsExpanding() const
    {
        return IsPlaying() && _expanding;
    }
    // While opening, follows the card to a new place or size (it grew, or the window moved).
    void Retarget(const QRect &geometry);

    // The card's content arrives in horizontal bands, one after another from the top: the
    // y coordinates (in the card) where each band after the first begins.
    void SetBands(QList<qreal> bandTops)
    {
        _bandTops = std::move(bandTops);
    }
    // While opening, the content is grabbed afresh from this every frame, so animations inside
    // the card (gauges filling) already play while it grows. Without it the snapshot stays.
    void SetLiveSource(std::function<QPixmap()> source)
    {
        _liveSource = std::move(source);
    }

    // How the card looks at `progress` (0 the capsule, 1 the card) inside `size`.
    static QRectF CardRect(QSizeF size, qreal progress);
    static qreal ContentOpacity(qreal progress);
    // How far band `index` (0 the top one) has arrived at `progress`.
    static qreal BandProgress(qreal progress, int index);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPixmap _snapshot;
    QList<qreal> _bandTops;
    std::function<QPixmap()> _liveSource;
    bool _expanding{false};
    qreal _cornerRadius{32};
    qreal _progress{0};
    QVariantAnimation _animation;
    std::function<void()> _done;
};

} // namespace Gui::Widget
