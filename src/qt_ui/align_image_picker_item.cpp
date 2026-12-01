#include "align_image_picker_item.h"

#include <QMouseEvent>
#include <QPainter>

AlignImagePickerItem::AlignImagePickerItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton);
}

void AlignImagePickerItem::setViewModel(AlignVideoViewModel *viewModel) {
    if (viewModel_ == viewModel) return;
    if (viewModel_) disconnect(viewModel_, nullptr, this, nullptr);
    viewModel_ = viewModel;
    if (viewModel_) {
        connect(viewModel_, &AlignVideoViewModel::previewChanged, this, [this] { update(); });
        connect(viewModel_, &AlignVideoViewModel::pointChanged, this, [this] { update(); });
    }
    update();
    emit viewModelChanged();
}

QRectF AlignImagePickerItem::imageRect() const {
    if (!viewModel_ || viewModel_->preview().isNull()) return {};
    const auto size = QSizeF(viewModel_->preview().size()).scaled(boundingRect().size(), Qt::KeepAspectRatio);
    return QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
}

void AlignImagePickerItem::paint(QPainter *painter) {
    const auto rect = imageRect();
    if (rect.isEmpty()) return;
    const auto &image = viewModel_->preview();
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(rect, image);

    const QPoint point(viewModel_->pointX(), viewModel_->pointY());
    if (!image.rect().contains(point)) return;
    const auto x = rect.x() + (point.x() + .5) * rect.width() / image.width();
    const auto y = rect.y() + (point.y() + .5) * rect.height() / image.height();
    painter->setClipRect(rect);
    for (const auto &pen : {QPen(Qt::black, 3), QPen(Qt::white, 1)}) {
        painter->setPen(pen);
        painter->drawLine(QPointF(x - 10, y), QPointF(x + 10, y));
        painter->drawLine(QPointF(x, y - 10), QPointF(x, y + 10));
    }
}

bool AlignImagePickerItem::pick(QPointF position) {
    const auto rect = imageRect();
    if (rect.isEmpty() || !rect.contains(position) || viewModel_->running()) return false;
    const auto &image = viewModel_->preview();
    const int x = int((position.x() - rect.x()) * image.width() / rect.width());
    const int y = int((position.y() - rect.y()) * image.height() / rect.height());
    viewModel_->setPoint({qMin(x, image.width() - 1), qMin(y, image.height() - 1)});
    return true;
}

void AlignImagePickerItem::mousePressEvent(QMouseEvent *event) {
    event->setAccepted(pick(event->position()));
}

void AlignImagePickerItem::mouseMoveEvent(QMouseEvent *event) {
    if (event->buttons() & Qt::LeftButton) pick(event->position());
}

void AlignImagePickerItem::mouseDoubleClickEvent(QMouseEvent *event) {
    event->setAccepted(pick(event->position()));
    if (event->isAccepted()) emit accepted();
}
