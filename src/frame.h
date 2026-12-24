// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KWindowShadow>
#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQmlIntegration/qqmlintegration.h>
#include <memory>

// The rounded corners of a window without a title bar: KWin draws the blur and the shadow.
class Frame : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(int radius MEMBER m_radius NOTIFY windowChanged)
    Q_PROPERTY(bool blur READ blur NOTIFY blurChanged)

public:
    explicit Frame(QObject *parent = nullptr);
    QWindow *window() const { return m_window; }
    void setWindow(QWindow *window);
    bool blur() const { return m_blur; } // without it the window has to be opaque

Q_SIGNALS:
    void windowChanged();
    void blurChanged();

private:
    void update();
    void updateShadow(bool on);

    QPointer<QWindow> m_window;
    std::unique_ptr<KWindowShadow> m_shadow;
    int m_radius = 12;
    qreal m_shadowScale = 0;
    bool m_blur = false;
};
