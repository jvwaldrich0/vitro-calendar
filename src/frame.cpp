// SPDX-License-Identifier: GPL-3.0-or-later
#include "frame.h"

#include <KWindowEffects>
#include <KWindowSystem>
#include <KX11Extras>
#include <QImage>
#include <QPainterPath>
#include <QRegion>
#include <cmath>

Frame::Frame(QObject *parent)
    : QObject(parent)
{
    connect(this, &Frame::windowChanged, this, &Frame::update);
    if (KWindowSystem::isPlatformX11())
        connect(KX11Extras::self(), &KX11Extras::compositingChanged, this, &Frame::update);
}

void Frame::setWindow(QWindow *window)
{
    if (window == m_window)
        return;
    m_window = window;
    if (window) {
        for (auto signal : {&QWindow::widthChanged, &QWindow::heightChanged})
            connect(window, signal, this, &Frame::update);
        connect(window, &QWindow::windowStateChanged, this, &Frame::update);
        connect(window, &QWindow::visibleChanged, this, &Frame::update);
        connect(window, &QWindow::screenChanged, this, &Frame::update);
    }
    Q_EMIT windowChanged();
}

void Frame::update()
{
    if (!m_window || !m_window->isVisible())
        return;
    const bool blur = KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);
    if (blur != m_blur) {
        m_blur = blur;
        Q_EMIT blurChanged();
    }
    const bool filled = m_window->windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen);
    QPainterPath path;
    // KWin cuts in whole pixels: keep its steps inside of the smooth corner
    const QRectF rect = QRectF(QPointF(), m_window->size()).adjusted(filled ? 0 : 1, filled ? 0 : 1, filled ? 0 : -1, filled ? 0 : -1);
    path.addRoundedRect(rect, filled ? 0 : m_radius - 1, filled ? 0 : m_radius - 1);
    KWindowEffects::enableBlurBehind(m_window, blur, QRegion(path.toFillPolygon().toPolygon()));
    updateShadow(!filled);
}

void Frame::updateShadow(bool on)
{
    // X11 wants the pixels of the screen, Wayland those of the window
    const qreal scale = KWindowSystem::isPlatformX11() ? m_window->devicePixelRatio() : 1;
    if (on && m_shadow && m_shadowScale == scale)
        return;
    m_shadow.reset();
    if (!on)
        return;
    m_shadowScale = scale;

    const qreal spread = 34 * scale, drop = 10 * scale, radius = m_radius * scale;
    const int side = std::ceil(spread + drop), corner = side + std::ceil(radius);
    const int size = 2 * corner + 1;
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    const QRectF box(side, side, size - 2 * side, size - 2 * side);
    // distance to the edge of a rounded rectangle, negative inside
    const auto distance = [&](qreal x, qreal y, const QRectF &r) {
        const qreal dx = std::abs(x - r.center().x()) - r.width() / 2 + radius, dy = std::abs(y - r.center().y()) - r.height() / 2 + radius;
        return std::hypot(qMax(dx, 0.0), qMax(dy, 0.0)) + qMin(qMax(dx, dy), 0.0) - radius;
    };
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const qreal outside = qBound(0.0, distance(x + 0.5, y + 0.5, box) + 0.5, 1.0);
            const qreal far = qBound(0.0, 1 - distance(x + 0.5, y + 0.5, box.translated(0, drop)) / spread, 1.0);
            const qreal line = qBound(0.0, 1.5 - distance(x + 0.5, y + 0.5, box), 1.0); // tells it apart from a dark background
            image.setPixel(x, y, qRgba(0, 0, 0, qRound(255 * outside * qMin(1.0, 0.42 * far * far * far + 0.22 * line))));
        }
    }

    const auto tile = [&](int x, int y, int w, int h) {
        auto tile = KWindowShadowTile::Ptr::create();
        tile->setImage(image.copy(x, y, w, h));
        return tile;
    };
    m_shadow = std::make_unique<KWindowShadow>();
    m_shadow->setTopLeftTile(tile(0, 0, corner, corner));
    m_shadow->setTopTile(tile(corner, 0, 1, corner));
    m_shadow->setTopRightTile(tile(corner + 1, 0, corner, corner));
    m_shadow->setRightTile(tile(corner + 1, corner, corner, 1));
    m_shadow->setBottomRightTile(tile(corner + 1, corner + 1, corner, corner));
    m_shadow->setBottomTile(tile(corner, corner + 1, 1, corner));
    m_shadow->setBottomLeftTile(tile(0, corner + 1, corner, corner));
    m_shadow->setLeftTile(tile(0, corner, corner, 1));
    m_shadow->setPadding(QMargins(side, side, side, side));
    m_shadow->setWindow(m_window);
    m_shadow->create();
}
