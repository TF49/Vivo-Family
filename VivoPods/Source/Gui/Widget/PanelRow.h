//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <optional>

#include <QAbstractButton>
#include <QVariantAnimation>

namespace Gui::Widget {

class ToggleSwitch;

// One row of the tray panel, after the rows of the macOS menu bar menus: an optional round
// glyph (filled with the accent colour while its device is connected), a title with an
// optional detail under it, and on the right a trailing text, a check mark, a chevron or a
// switch. The whole row is the button; with a switch, clicking it flips the switch.
class PanelRow : public QAbstractButton
{
    Q_OBJECT

public:
    enum class Glyph { None, Earbuds, Phone, Watch, Add };

    explicit PanelRow(QWidget *parent = nullptr);

    void SetGlyph(Glyph glyph);
    // The glyph's circle is filled with the accent colour.
    void SetLit(bool lit);
    void SetTitle(const QString &title);
    void SetDetail(const QString &detail);
    void SetTrailing(const QString &trailing);
    void SetCheckMark(bool checked);
    // A chevron pointing right, or down while expanded.
    void SetChevron(std::optional<bool> expanded);
    // Room on the left, for the choices under an expanded row.
    void SetIndent(int indent);
    // Gives the row a switch on the right.
    void SetSwitch(bool checked);
    ToggleSwitch *Switch() const
    {
        return _switch;
    }

    const QString &Title() const
    {
        return _title;
    }
    const QString &Detail() const
    {
        return _detail;
    }
    bool HasCheckMark() const
    {
        return _checkMark;
    }

    QSize sizeHint() const override;

Q_SIGNALS:
    void Toggled(bool checked);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    Glyph _glyph{Glyph::None};
    bool _lit{false};
    QString _title, _detail, _trailing;
    bool _checkMark{false};
    std::optional<bool> _chevron;
    int _indent{0};
    ToggleSwitch *_switch{nullptr};
    qreal _hover{0.0};
    QVariantAnimation _hoverAnimation;

    void AnimateHover(qreal to);
    void PaintGlyph(QPainter &painter, const QRectF &circle) const;
};

} // namespace Gui::Widget
