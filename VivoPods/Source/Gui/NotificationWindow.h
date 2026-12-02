#pragma once

#include <memory>

#include <QWidget>
#include <QTimer>
#include <QRect>
#include <QPointer>

#include "Widget/PopupReveal.h"

class QLabel;
class QScreen;
class QSpacerItem;

namespace Gui {

namespace Widget {
class ActivityIndicator;
class CloseButton;
class SnapshotFade;
} // namespace Widget

// A single non-activating card whose content is replaced as a connection progresses.
class NotificationWindow : public QWidget
{
    Q_OBJECT

public:
    explicit NotificationWindow(QWidget *parent = nullptr);
    ~NotificationWindow() override;
    void Show(
        const QString &title, const QString &message, bool warning, bool pending,
        const QRect &trayGeometry);
    // Shrinks the card back into a capsule and away.
    void Dismiss();
    bool IsRevealing() const
    {
        return _reveal->IsPlaying();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QLabel *_title;
    QLabel *_message;
    // Spins before the message's first line while a connection is pending, as on iOS.
    Widget::ActivityIndicator *_activity;
    Widget::CloseButton *_close;
    // Push the title or the close button down so both share the first line's centre.
    QSpacerItem *_titleOffset;
    QSpacerItem *_closeOffset;
    QTimer _autoHide{this};
    QTimer _placementTimer{this};
    QPointer<QScreen> _targetScreen;
    bool _warning{false};
    // The card grows out of a capsule and shrinks back into one, like the battery card.
    std::unique_ptr<Widget::PopupReveal> _reveal;
    // Pictures for the reveal leave the outline out; it outlines its growing shape itself.
    bool _grabbingSnapshot{false};
    QPixmap GrabSnapshot();
    // New words dissolving in over the old ones while the card stays up.
    Widget::SnapshotFade *_contentFade;

    void ApplyTheme();
    void AlignCloseWithTitle();
    void PlaceActivity();
    void Place();
};

} // namespace Gui
