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

#include "Transition.h"

#include "../Motion.h"

namespace Gui::Widget {

Transition::Transition(QWidget *target)
    : QObject{target}, _target{target}, _effect{new QGraphicsOpacityEffect{target}},
      _fade{_effect, "opacity"}, _move{target, "pos"}
{
    _effect->setOpacity(1.0);
    // Only on while a fade runs. The effect paints the widget from a cache that a move of a parent
    // does not refresh, so a widget left with it on can show where it was before the card grew.
    _effect->setEnabled(false);
    target->setGraphicsEffect(_effect);
    _shown = !target->isHidden();

    _fade.setDuration(kFadeDuration);
    _fade.setEasingCurve(Motion::Enter());
    connect(&_fade, &QPropertyAnimation::finished, this, [this] {
        if (!_shown && _target) {
            _target->hide();
        }
        _effect->setOpacity(1.0);
        _effect->setEnabled(false);
    });

    _move.setDuration(kMoveDuration);
    _move.setEasingCurve(Motion::Enter());
}

QPoint Transition::RestPosition() const
{
    return _move.state() == QAbstractAnimation::Running ? _move.endValue().toPoint()
                                                        : _target->pos();
}

void Transition::RiseIntoPlace()
{
    if (_rise == 0) {
        return;
    }
    const QPoint rest = RestPosition();
    _move.stop();
    _move.setStartValue(rest + QPoint{0, _rise});
    _move.setEndValue(rest);
    _target->move(rest + QPoint{0, _rise});
    _move.start();
}

void Transition::SetShown(bool shown, bool animate)
{
    if (_target == nullptr) {
        return;
    }
    const bool wasShown = _shown;
    _shown = shown;

    if (!animate) {
        _fade.stop();
        _effect->setOpacity(1.0);
        _effect->setEnabled(false);
        _target->setVisible(shown);
        return;
    }

    if (shown) {
        if (!wasShown || _target->isHidden()) {
            if (_target->isHidden()) {
                _effect->setEnabled(true);
                _effect->setOpacity(0.0);
                _target->show();
                RiseIntoPlace();
            }
        }
        else if (_fade.state() != QAbstractAnimation::Running) {
            return; // already fully shown
        }
        _fade.stop();
        _effect->setEnabled(true);
        _fade.setStartValue(_effect->opacity());
        _fade.setEndValue(1.0);
        _fade.start();
    }
    else {
        if (_target->isHidden()) {
            return;
        }
        if (!wasShown && _fade.state() == QAbstractAnimation::Running) {
            return; // already fading out
        }
        _fade.stop();
        _effect->setEnabled(true);
        _fade.setStartValue(_effect->opacity());
        _fade.setEndValue(0.0);
        _fade.start();
    }
}

void Transition::MoveTo(QPoint position, bool animate)
{
    if (_target == nullptr) {
        return;
    }
    const bool moving = _move.state() == QAbstractAnimation::Running;
    if ((moving && _move.endValue().toPoint() == position) ||
        (!moving && _target->pos() == position))
    {
        return;
    }
    _move.stop();
    if (!animate || _target->isHidden()) {
        _target->move(position);
        return;
    }
    _move.setStartValue(_target->pos());
    _move.setEndValue(position);
    _move.start();
}

void Transition::Refresh(bool animate)
{
    if (_target == nullptr || !animate || _target->isHidden() || !_shown) {
        return;
    }
    _fade.stop();
    _effect->setEnabled(true);
    _fade.setStartValue(_rise == 0 ? 0.25 : 0.0);
    _fade.setEndValue(1.0);
    _fade.start();
    RiseIntoPlace();
}

} // namespace Gui::Widget
