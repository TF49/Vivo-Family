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

#include "PopupReveal.h"

#include <algorithm>

#include <QPainter>
#include <QPainterPath>

#include "../Motion.h"
#include "../Theme.h"

namespace Gui::Widget {

namespace {

// The capsule the card grows out of, near its bottom edge.
constexpr QSizeF kCapsuleSize{150, 44};
constexpr qreal kCapsuleBottomMargin = 28;
// The whole card rises this far while it opens.
constexpr qreal kRise = 18;
// Each band of content waits this share of the run after the one above, takes `kBandSpan` to
// arrive, and rises `kBandRise` pixels into place.
constexpr qreal kBandStart = 0.3, kBandDelay = 0.08, kBandSpan = 0.45, kBandRise = 8;

qreal Lerp(qreal from, qreal to, qreal t)
{
    return from + (to - from) * t;
}

} // namespace

PopupReveal::PopupReveal()
    : QWidget{
          nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                       Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus |
                       Qt::NoDropShadowWindowHint}
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAutoFillBackground(false);

    connect(&_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _progress = value.toReal();
        if (_expanding && _liveSource) {
            if (auto frame = _liveSource(); !frame.isNull()) {
                _snapshot = std::move(frame);
            }
        }
        update();
    });
    connect(&_animation, &QVariantAnimation::finished, this, [this] {
        if (auto done = std::exchange(_done, {})) {
            done();
        }
    });
}

QRectF PopupReveal::CardRect(QSizeF size, qreal progress)
{
    const QRectF card{QPointF{0, 0}, size};
    const QRectF capsule{
        (size.width() - kCapsuleSize.width()) / 2,
        size.height() - kCapsuleBottomMargin - kCapsuleSize.height(), kCapsuleSize.width(),
        kCapsuleSize.height()};
    const qreal t = std::clamp(progress, 0.0, 1.0);
    return QRectF{
        QPointF{Lerp(capsule.left(), card.left(), t), Lerp(capsule.top(), card.top(), t)},
        QPointF{Lerp(capsule.right(), card.right(), t), Lerp(capsule.bottom(), card.bottom(), t)}}
        .translated(0, (1.0 - t) * kRise);
}

qreal PopupReveal::BandProgress(qreal progress, int index)
{
    static const QEasingCurve curve{QEasingCurve::OutCubic};
    const qreal start = kBandStart + kBandDelay * index;
    return curve.valueForProgress(std::clamp((progress - start) / kBandSpan, 0.0, 1.0));
}

qreal PopupReveal::ContentOpacity(qreal progress)
{
    // The content arrives once the card has mostly grown, so it never looks squeezed.
    return std::clamp((progress - 0.35) / 0.55, 0.0, 1.0);
}

void PopupReveal::Play(
    const QPixmap &snapshot, const QRect &geometry, qreal cornerRadius, bool expand,
    std::function<void()> done)
{
    _animation.stop();
    _done = std::move(done);
    _snapshot = snapshot;
    _expanding = expand;
    _cornerRadius = cornerRadius;

    setGeometry(geometry);

    // A reversed animation picks up wherever the previous one left the card.
    const qreal from = isVisible() ? _progress : (expand ? 0.0 : 1.0);
    const qreal to = expand ? 1.0 : 0.0;
    const int fullDuration = expand ? kExpandDuration : kCollapseDuration;
    _animation.setStartValue(from);
    _animation.setEndValue(to);
    _animation.setDuration((std::max)(1, qRound(fullDuration * std::abs(to - from))));
    _animation.setEasingCurve(expand ? Motion::Enter() : Motion::Exit());

    _progress = from;
    show();
    raise();
    _animation.start();
}

void PopupReveal::Stop()
{
    _done = {};
    _animation.stop();
    hide();
}

void PopupReveal::Retarget(const QRect &geometry)
{
    if (IsExpanding() && geometry != this->geometry()) {
        setGeometry(geometry);
        update();
    }
}

bool PopupReveal::IsPlaying() const
{
    return _animation.state() == QAbstractAnimation::Running;
}

void PopupReveal::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRectF card = CardRect(size(), _progress);
    const qreal capsuleRadius = kCapsuleSize.height() / 2;
    const qreal radius = Lerp(capsuleRadius, _cornerRadius, std::clamp(_progress, 0.0, 1.0));
    const qreal opacity = std::clamp(_progress * 3.0, 0.0, 1.0); // the capsule fades in fast

    QPainterPath shape;
    shape.addRoundedRect(card, radius, radius);

    painter.setOpacity(opacity);
    Theme::PaintCardSurface(painter, card, radius, false);

    // The finished card, slightly smaller while it grows, shown through the growing shape.
    const qreal content = ContentOpacity(_progress);
    if (content > 0.0 && !_snapshot.isNull()) {
        painter.save();
        painter.setClipPath(shape);
        const qreal scale = Lerp(0.94, 1.0, content);
        const QPointF center = card.center();
        painter.translate(center);
        painter.scale(scale, scale);
        painter.translate(-QPointF{width() / 2.0, height() / 2.0});

        // Band by band from the top, each fading in as it rises into place.
        const qreal dpr = _snapshot.devicePixelRatio();
        QList<qreal> edges{0.0};
        edges.append(_bandTops);
        edges.append(static_cast<qreal>(height()));
        for (int i = 0; i + 1 < edges.size(); ++i) {
            const qreal top = edges[i], bottom = edges[i + 1];
            if (bottom <= top) {
                continue;
            }
            const qreal arrived = BandProgress(_progress, i);
            if (arrived <= 0.0) {
                continue;
            }
            painter.setOpacity(opacity * arrived);
            const QRectF target{0, top + (1.0 - arrived) * kBandRise, width() * 1.0, bottom - top};
            const QRectF source{0, top * dpr, width() * dpr, (bottom - top) * dpr};
            painter.drawPixmap(target, _snapshot, source);
        }
        painter.restore();
    }

    // Outlined over the content, as the real card is once it takes over.
    Theme::PaintCardOutline(painter, card, radius);
}

} // namespace Gui::Widget
