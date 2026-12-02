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

#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

namespace Gui::Widget {

// Lays a picture of what was on screen over the change underneath and fades it away, so a new
// theme or another page dissolves in instead of cutting over. It ignores the mouse and hides
// itself when done.
class SnapshotFade : public QWidget
{
    Q_OBJECT

public:
    explicit SnapshotFade(QWidget *parent);

    // Covers `area` (in the parent) with `snapshot` and fades it out over `duration` ms, drifting
    // it by `drift` on the way.
    void Play(const QPixmap &snapshot, const QRect &area, int duration, QPoint drift = {});
    void Stop();
    bool IsPlaying() const
    {
        return _animation.state() == QAbstractAnimation::Running;
    }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPixmap _snapshot;
    QPoint _drift;
    qreal _progress{0.0};
    QVariantAnimation _animation;
};

} // namespace Gui::Widget
