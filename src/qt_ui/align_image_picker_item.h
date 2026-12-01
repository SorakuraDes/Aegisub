#pragma once

#include "viewmodels/align_video_vm.h"

#include <QQuickPaintedItem>

class AlignImagePickerItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(AlignVideoViewModel *viewModel READ viewModel WRITE setViewModel NOTIFY viewModelChanged)

public:
    explicit AlignImagePickerItem(QQuickItem *parent = nullptr);

    AlignVideoViewModel *viewModel() const { return viewModel_; }
    void setViewModel(AlignVideoViewModel *viewModel);
    void paint(QPainter *painter) override;

signals:
    void viewModelChanged();
    void accepted();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QRectF imageRect() const;
    bool pick(QPointF position);
    AlignVideoViewModel *viewModel_ = nullptr;
};
