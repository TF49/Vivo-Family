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

//
// The original code of this widget was taken from another project.
// https://github.com/feiyangqingyun/QWidgetDemo
//
// And a lot of modifications were made to fit the needs of the project
//
// The author of the original project has licensed "Feel free to use" in the "About" section of
// the GitHub repository, and the code is licensed under the "Mulan PSL License" as well.
//

#pragma once

#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

namespace Gui::Widget {

class Battery : public QWidget
{
    Q_OBJECT

    Q_PROPERTY(ValueType minValue READ getMinValue WRITE setMinValue)
    Q_PROPERTY(ValueType maxValue READ getMaxValue WRITE setMaxValue)
    Q_PROPERTY(ValueType alarmValue READ getAlarmValue WRITE setAlarmValue)
    Q_PROPERTY(ValueType value READ getValue WRITE setValue)

    Q_PROPERTY(qreal borderWidth READ getBorderWidth WRITE setBorderWidth)
    Q_PROPERTY(qreal borderRadius READ getBorderRadius WRITE setBorderRadius)
    Q_PROPERTY(qreal backgroundRadius READ getBackgroundRadius WRITE setBackgroundRadius)
    Q_PROPERTY(qreal headRadius READ getHeadRadius WRITE setHeadRadius)

    Q_PROPERTY(QColor borderColor READ getBorderColor WRITE setBorderColor)
    Q_PROPERTY(QColor alarmColor READ getAlarmColor WRITE setAlarmColor)
    Q_PROPERTY(QColor normalColor READ getNormalColor WRITE setNormalColor)

    Q_PROPERTY(Shape shape READ getShape WRITE setShape)
    Q_PROPERTY(bool isCharging READ isCharging WRITE setCharging)
    Q_PROPERTY(bool isShowText READ isShowText WRITE setShowText)
    Q_PROPERTY(qreal textPadding READ getTextPadding WRITE setTextPadding)

public:
    using ValueType = quint32;

    // `Bar` is the classic battery outline with the percentage underneath; `Ring` is the thin
    // circular gauge iOS shows for AirPods: bolt inside while charging, "<badge> 95%" below.
    enum class Shape {
        Bar,
        Ring,
    };
    Q_ENUM(Shape)

    // Small glyph in front of the percentage, telling which part the ring belongs to.
    enum class Badge {
        None,
        Left,
        Right,
        Case,
    };
    Q_ENUM(Badge)

    // The device drawn inside a ring, as in the iOS Batteries widget. With one, the charging bolt
    // moves from the ring into the label.
    enum class Glyph {
        None,
        Phone,
        LeftEarbud,
        RightEarbud,
        Case,
        Watch,
    };
    Q_ENUM(Glyph)

    // Space a ring keeps above itself, so the low-battery halo and swell are never clipped.
    static constexpr int kRingHaloRoom = 5;

    explicit Battery(QWidget *parent = nullptr);

    Shape getShape() const;
    Badge getBadge() const;
    Glyph getGlyph() const;

    ValueType getMinValue() const;
    ValueType getMaxValue() const;
    ValueType getAlarmValue() const;
    ValueType getValue() const;

    qreal getBorderWidth() const;
    qreal getBorderRadius() const;
    qreal getBackgroundRadius() const;
    qreal getHeadRadius() const;

    QColor getBorderColor() const;
    QColor getAlarmColor() const;
    QColor getNormalColor() const;
    QColor getChargingIconColor() const;

    bool isCharging() const;
    bool isShowText() const;
    qreal getTextPadding() const;

    // Ring only: value and charging changes are animated (the arc sweeps and the number counts,
    // the bolt pops in and breathes while charging, a drop to the alarm level pulses once).
    // Off by default, so the taskbar gauges stay still.
    void setAnimated(bool animated);
    // The arc sweeps up from empty after `delayMs`, for the popup opening.
    void playIntro(int delayMs);
    // What the arc shows right now, which trails `getValue()` while it sweeps. For tests.
    qreal displayedValue() const
    {
        return _displayValue;
    }
    bool isSweeping() const
    {
        return _sweep.state() == QAbstractAnimation::Running;
    }
    bool isPulsing() const
    {
        return _alarmPulse.state() == QAbstractAnimation::Running;
    }

    // QSize sizeHint() const override;
    // QSize minimumSizeHint() const override;

public Q_SLOTS:
    void setShape(Shape shape);
    void setBadge(Badge badge);
    void setGlyph(Glyph glyph);
    void setRange(ValueType minValue, ValueType maxValue);

    void setMinValue(ValueType value);
    void setMaxValue(ValueType value);
    void setAlarmValue(ValueType value);
    void setValue(ValueType value);

    void setBorderWidth(qreal value);
    void setBorderRadius(qreal value);
    void setBackgroundRadius(qreal value);
    void setHeadRadius(qreal value);

    void setBorderColor(const QColor &value);
    void setAlarmColor(const QColor &value);
    void setNormalColor(const QColor &value);
    void setChargingIconColor(const QColor &value);

    void setCharging(bool value);
    void setShowText(bool value);
    void setTextPadding(qreal value);

    void setBatterySize(int width, int height);

Q_SIGNALS:
    void valueChanged(ValueType value);
    void chargingStateChanged(bool isCharging);

private:
    constexpr static inline qreal ChargingPadding = 3;
    // The part badge in front of a ring's percentage, as a share of the line height.
    constexpr static inline qreal kBadgeShare = 0.86;

    ValueType _minValue{0};
    ValueType _maxValue{100};
    ValueType _alarmValue{20};
    ValueType _value{0};

    qreal _borderWidth{2};
    qreal _borderRadius{2};
    qreal _backgroundRadius{2};
    qreal _headRadius{2};

    QColor _borderColor{142, 142, 146};
    QColor _normalColor{101, 196, 102};
    QColor _alarmColor{235, 77, 61};
    QColor _chargingIconColor{Qt::black};

    Shape _shape{Shape::Bar};
    Badge _badge{Badge::None};
    Glyph _glyph{Glyph::None};
    bool _isCharging{false};
    bool _isShowText{true};
    qreal _textPadding{10};

    QRectF _batteryRect{};
    QRectF _headRect{};
    QRectF _chargingRect{};
    QRectF _textRect{};

    QSizeF _batterySize{};

    bool _animated{false};
    qreal _displayValue{0};
    // The arc sweeps from `_sweepFrom` to `_value`, after waiting `_sweepDelayShare` of the run.
    qreal _sweepFrom{0};
    qreal _sweepDelayShare{0};
    QVariantAnimation _sweep;
    qreal _boltScale{1.0};
    QVariantAnimation _boltPop;
    qreal _boltBreath{1.0};
    QVariantAnimation _boltBreathing;
    qreal _alarmLevel{0.0}; // 0 at rest, 1 at the top of a pulse
    QVariantAnimation _alarmPulse;
    // The intro's later beats; restarted, never stacked, when the popup opens again quickly.
    QTimer _introBolt, _introAlarm;

    bool animates() const;
    void startSweep(qreal from, int delayMs);
    void updateBreathing();
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

    void paintBar(QPainter &painter);
    void paintRing(QPainter &painter);

    void drawBorder(QPainter &painter);
    void drawBackground(QPainter &painter);
    void drawHead(QPainter &painter);
    void drawChargingIcon(QPainter &painter);
    void drawText(QPainter &painter);

    void drawRingTrack(QPainter &painter, const QRectF &rect, qreal penWidth);
    void drawRingProgress(QPainter &painter, const QRectF &rect, qreal penWidth);
    void drawRingBolt(QPainter &painter, const QRectF &rect);
    void drawRingGlyph(QPainter &painter, const QRectF &rect);
    // Room the label keeps for the bolt in front of the percentage while there is a glyph.
    qreal getRingBoltWidth(const QFontMetricsF &metrics) const;
    void drawRingLabel(QPainter &painter, const QRectF &rect);
    void drawBadge(QPainter &painter, const QRectF &rect);
    void drawChargingGlyph(QPainter &painter, const QRectF &rect, const QColor &color);

    QColor getLevelColor() const;
    QFont getRingLabelFont() const;
    qreal getRingBadgeWidth(const QFontMetricsF &metrics) const;
    void updateFixedSize();

    qreal getHeadWidth() const;
    qreal getChargingIconWidth() const;

protected:
    void paintEvent(QPaintEvent *event) override;
};
} // namespace Gui::Widget
