#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class AssFile;
class VideoViewModel;

class ResampleViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int sourceWidth READ sourceWidth NOTIFY sourceChanged)
    Q_PROPERTY(int sourceHeight READ sourceHeight NOTIFY sourceChanged)
    Q_PROPERTY(int scriptWidth READ scriptWidth NOTIFY sourceChanged)
    Q_PROPERTY(int scriptHeight READ scriptHeight NOTIFY sourceChanged)
    Q_PROPERTY(int scriptMatrixIndex READ scriptMatrixIndex NOTIFY sourceChanged)
    Q_PROPERTY(int videoWidth READ videoWidth NOTIFY videoDimensionsChanged)
    Q_PROPERTY(int videoHeight READ videoHeight NOTIFY videoDimensionsChanged)
    Q_PROPERTY(int videoMatrixIndex READ videoMatrixIndex NOTIFY videoDimensionsChanged)
    Q_PROPERTY(QStringList matrixNames READ matrixNames CONSTANT)

public:
    ResampleViewModel(AssFile *file, VideoViewModel *videoVM, QObject *parent = nullptr);

    int sourceWidth() const { return source_width_; }
    int sourceHeight() const { return source_height_; }
    int scriptWidth() const { return source_width_; }
    int scriptHeight() const { return source_height_; }
    int scriptMatrixIndex() const { return script_matrix_index_; }
    int videoWidth() const;
    int videoHeight() const;
    int videoMatrixIndex() const;
    QStringList matrixNames() const;

    Q_INVOKABLE void refreshSource();
    // Returns false for invalid input without modifying the script.
    Q_INVOKABLE bool apply(const QString &width, const QString &height);
    Q_INVOKABLE bool applyWithArMode(int destWidth, int destHeight, int arMode);
    Q_INVOKABLE bool applyFull(int sourceX, int sourceY, int destX, int destY, int arMode,
                               int marginLeft, int marginRight, int marginTop, int marginBottom,
                               int sourceMatrixIndex, int destMatrixIndex);

signals:
    void sourceChanged();
    void videoDimensionsChanged();

private:
    AssFile *file_;
    VideoViewModel *video_vm_;
    int source_width_ = 384;
    int source_height_ = 288;
    int script_matrix_index_ = 3; // TV.709 default when YCbCr Matrix is empty
};
