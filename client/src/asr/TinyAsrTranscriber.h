#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>

namespace itl {

struct TinyAsrSegment {
    double start = 0.0;
    double end = 0.0;
    QString text;
};

// Decodes any ffmpeg-readable recording into 16 kHz mono float PCM and runs
// TinyASR's full-context file recognizer.
bool transcribeRecordingSegments(const QString &audioPath,
                                 const QString &modelPath,
                                 const QString &vadPath,
                                 const QString &language,
                                 const std::function<void(double positionSec, float fraction)> &progress,
                                 QList<TinyAsrSegment> *segments,
                                 QString *error,
                                 std::atomic_bool *cancel = nullptr);

bool transcribeRecording(const QString &audioPath,
                         const QString &modelPath,
                         const QString &vadPath,
                         const QString &language,
                         const std::function<void(double positionSec, float fraction)> &progress,
                         QString *text,
                         QString *error);

bool tinyAsrAvailable();

// A recording on disk. Dual-track calls (separate _manager and _caller files)
// are grouped into one entry so they can be transcribed as a speaker-labeled
// dialogue.
struct RecordingEntry {
    QString title;
    QString primaryAudioPath;
    QStringList audioPaths;
    QString transcriptPath;
    qint64 startedAtMs = 0;
    bool dualTrack = false;
    bool isOperatorTrackFirst = true;
};

QList<RecordingEntry> listRecordings(const QString &directory);
QString recordingTranscriptPath(const QString &audioPath);
QString recordingDisplayName(const QString &baseName);

struct TranscriptionJob {
    QStringList audioPaths;
    QString outputPath;
};

class TinyAsrBatchWorker : public QObject {
    Q_OBJECT

public:
    TinyAsrBatchWorker(QList<TranscriptionJob> jobs, QString modelPath,
                       QString vadPath, QString language, QObject *parent = nullptr);
    void requestCancel() { m_cancel.store(true); }

public slots:
    void run();

signals:
    void fileProgress(int index, double positionSec, float fraction);
    void fileFinished(int index, const QString &outputPath, const QString &text,
                      const QString &error);
    void batchFinished();

private:
    QList<TranscriptionJob> m_jobs;
    QString m_modelPath;
    QString m_vadPath;
    QString m_language;
    std::atomic_bool m_cancel{false};
};

} // namespace itl
