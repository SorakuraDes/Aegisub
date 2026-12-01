#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantMap>

class AssFile;
class SubtitleGridModel;
class VideoViewModel;

class TimingProcessorViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList styles READ styles NOTIFY changed)
    Q_PROPERTY(QVariantList checkedStyles READ checkedStyles NOTIFY changed)
    Q_PROPERTY(QVariantMap options READ options NOTIFY changed)
    Q_PROPERTY(bool keyframesAvailable READ keyframesAvailable NOTIFY changed)
    Q_PROPERTY(bool canApply READ canApply NOTIFY changed)

public:
    TimingProcessorViewModel(AssFile &file, SubtitleGridModel &grid, VideoViewModel &video);
    QStringList styles() const { return styles_; }
    QVariantList checkedStyles() const { return checked_; }
    QVariantMap options() const { return options_; }
    bool keyframesAvailable() const;
    bool canApply() const;

    Q_INVOKABLE void open();
    Q_INVOKABLE void checkStyle(int index, bool checked);
    Q_INVOKABLE void checkAll(bool checked);
    Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
    Q_INVOKABLE bool apply();

signals:
    void changed();
    void notice(const QString &message);

private:
    AssFile &file_;
    SubtitleGridModel &grid_;
    VideoViewModel &video_;
    QStringList styles_;
    QVariantList checked_;
    QVariantMap options_;
};
