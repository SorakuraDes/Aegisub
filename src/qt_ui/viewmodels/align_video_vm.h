#pragma once

#include "../align_video_search.h"
#include "../../video_frame.h"

#include <QObject>
#include <QTimer>

class AssFile;
class SubtitleGridModel;
class VideoViewModel;

class AlignVideoViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int pointX READ pointX WRITE setPointX NOTIFY pointChanged)
    Q_PROPERTY(int pointY READ pointY WRITE setPointY NOTIFY pointChanged)
    Q_PROPERTY(QColor targetColor READ targetColor WRITE setTargetColor NOTIFY targetColorChanged)
    Q_PROPERTY(int tolerance READ tolerance WRITE setTolerance NOTIFY toleranceChanged)
    Q_PROPERTY(bool maximized READ maximized NOTIFY previewChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool canApply READ canApply NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)

public:
    AlignVideoViewModel(AssFile &file, SubtitleGridModel &grid, VideoViewModel &video);
    ~AlignVideoViewModel() override;

    int pointX() const { return point_.x(); }
    int pointY() const { return point_.y(); }
    QColor targetColor() const { return color_; }
    int tolerance() const { return tolerance_; }
    bool maximized() const { return maximized_; }
    bool running() const { return search_.has_value(); }
    bool canApply() const;
    QString statusText() const { return status_; }
    const QImage &preview() const { return preview_; }

    void setPointX(int x) { setPoint({x, point_.y()}); }
    void setPointY(int y) { setPoint({point_.x(), y}); }
    void setPoint(QPoint point);
    void setTargetColor(QColor color);
    void setTolerance(int tolerance);

    Q_INVOKABLE bool open();
    Q_INVOKABLE void close();
    Q_INVOKABLE void applyAlign();

signals:
    void previewChanged();
    void pointChanged();
    void targetColorChanged();
    void toleranceChanged();
    void stateChanged();
    void closeRequested();

private:
    void saveTolerance();
    void stepSearch();
    void endSearch(QString status = {});

    AssFile &file_;
    SubtitleGridModel &grid_;
    VideoViewModel &video_;
    VideoFrame referenceFrame_{};
    VideoFrame searchFrame_{};
    QImage preview_;
    QPoint point_;
    QColor color_ = Qt::white;
    int tolerance_ = 20;
    int reference_ = -1;
    int lineId_ = 0;
    bool maximized_ = false;
    bool open_ = false;
    QString status_;
    QTimer searchTimer_;
    std::optional<aegisub_qt::AlignVideoSearch> search_;
};
