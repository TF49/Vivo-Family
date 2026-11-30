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

#include "SnapshotFade.h"

#include <QPainter>

#include "../Motion.h"

namespace Gui::Widget {

SnapshotFade::SnapshotFade(QWidget *parent) : QWidget{parent}
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    hide();

    _animation.setStartValue(0.0);
    _animation.setEndValue(1.0);
    _animation.setEasingCurve(Motion::Enter());
    connect(&_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _progress = value.toReal();
        update();
    });
    connect(&_animation, &QVariantAnimation::finished, this, [this] {
        hide();
        _snapshot = {};
    });
}

void SnapshotFade::Play(const QPixmap &snapshot, const QRect &area, int duration, QPoint drift)
{
    _animation.stop();
    if (snapshot.isNull() || !Motion::Enabled()) {
        Stop();
        return;
    }
    _snapshot = snapshot;
    _drift = drift;
    _progress = 0.0;
    setGeometry(area);
    raise();
    show();
    _animation.setDuration(duration);
    _animation.start();
}

void SnapshotFade::Stop()
{
    _animation.stop();
    _snapshot = {};
    hide();
}

void SnapshotFade::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (_snapshot.isNull()) {
        return;
    }
    QPainter painter{this};
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setOpacity(1.0 - _progress);
    painter.drawPixmap(QPointF{_drift} * _progress, _snapshot);
}

} // namespace Gui::Widget
