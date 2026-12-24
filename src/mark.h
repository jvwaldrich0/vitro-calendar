// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QtQmlIntegration/qqmlintegration.h>

// The path of an icon of 24x24, in one color. A Shape would do the same, but without a GPU
// it isn't cut at the edges of a list.
class Mark : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString path MEMBER m_path NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)

public:
    explicit Mark(QQuickItem *parent = nullptr);
    void paint(QPainter *painter) override;
    static void draw(QPainter *painter, const QRectF &box, const QString &path, const QColor &color);

Q_SIGNALS:
    void changed();

private:
    QString m_path;
    QColor m_color;
};
