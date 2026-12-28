#include "TinyAsrTranscriber.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QMutex>
#include <QMutexLocker>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>
#include <QVector>

#include <algorithm>
#include <memory>
#include <vector>

#ifdef OSC_HAVE_TINYASR
#include "tinyasr.h"
#endif

Q_LOGGING_CATEGORY(lcAsr, "itl.asr")

namespace itl {

namespace {

const QStringList &audioNameFilters()
{
    static const QStringList filters = {
        QStringLiteral("*.mp3"), QStringLiteral("*.wav"),
        QStringLiteral("*.m4a"), QStringLiteral("*.ogg"),
    };
    return filters;
}

QString stripTrackSuffix(const QString &baseName, bool *isManager, bool *isCaller)
{
    if (isManager) *isManager = false;
    if (isCaller) *isCaller = false;
    if (baseName.endsWith(QStringLiteral("_manager"))) {
        if (isManager) *isManager = true;
        return baseName.left(baseName.size() - 8);
    }
    if (baseName.endsWith(QStringLiteral("_caller"))) {
        if (isCaller) *isCaller = true;
        return baseName.left(baseName.size() - 7);
    }
    return baseName;
}

qint64 parseRecordingStartMs(const QString &baseName, qint64 fallbackMs)
{
    static const QRegularExpression stampRe(
        QStringLiteral("(\\d{2})\\.(\\d{2})\\.(\\d{4})_(\\d{2})-(\\d{2})-(\\d{2})"));
    const QRegularExpressionMatch match = stampRe.match(baseName);
    if (match.hasMatch()) {
        const QDateTime dt(QDate(match.captured(3).toInt(), match.captured(2).toInt(),
                                 match.captured(1).toInt()),
                           QTime(match.captured(4).toInt(), match.captured(5).toInt(),
                                 match.captured(6).toInt()));
        if (dt.isValid()) {
            return dt.toMSecsSinceEpoch();
        }
    }
    return fallbackMs;
}

} // namespace

QString recordingDisplayName(const QString &baseName)
{
    QString base = baseName;
    bool manager = false;
    bool caller = false;
    base = stripTrackSuffix(base, &manager, &caller);
    static const QRegularExpression stampRe(
        QStringLiteral("(\\d{2})\\.(\\d{2})\\.(\\d{4})_(\\d{2})-(\\d{2})-(\\d{2})"));
    QString pretty = base;
    pretty.remove(stampRe);
    pretty.replace(QLatin1Char('_'), QLatin1Char(' '));
    pretty = pretty.trimmed();
    return pretty.isEmpty() ? base : pretty;
}

namespace {
QString transcriptPathInDirectory(const QDir &dir, const QString &base)
{
    const QString asrDirPath = dir.filePath(QStringLiteral("ASR"));
    const QString asrPath = QDir(asrDirPath).filePath(base + QStringLiteral(".txt"));
    const QString legacyPath = dir.filePath(base + QStringLiteral(".txt"));
    // Older builds stored transcripts next to the audio recording. Move them
    // into the dedicated ASR subdirectory so both are kept separate.
    if (!QFileInfo::exists(asrPath) && QFileInfo::exists(legacyPath)) {
        if (QDir(dir).mkpath(QStringLiteral("ASR"))) {
            QFile::rename(legacyPath, asrPath);
        }
    }
    return asrPath;
}
} // namespace

QString recordingTranscriptPath(const QString &audioPath)
{
    const QFileInfo info(audioPath);
    const QString base = stripTrackSuffix(info.completeBaseName(), nullptr, nullptr);
    return transcriptPathInDirectory(QDir(info.absolutePath()), base);
}

QList<RecordingEntry> listRecordings(const QString &directory)
{
    QDir dir(directory);
    if (directory.trimmed().isEmpty() || !dir.exists()) {
        return {};
    }

    struct Group {
        QFileInfo combined;
        QFileInfo manager;
        QFileInfo caller;
    };
    QMap<QString, Group> groups;
    const QFileInfoList files = dir.entryInfoList(audioNameFilters(), QDir::Files | QDir::Readable, QDir::Time);
    for (const QFileInfo &info : files) {
        const QString baseName = info.completeBaseName();
        bool manager = false;
        bool caller = false;
        const QString base = stripTrackSuffix(baseName, &manager, &caller);
        Group &group = groups[base];
        if (manager) {
            group.manager = info;
        } else if (caller) {
            group.caller = info;
        } else {
            group.combined = info;
        }
    }

    QList<RecordingEntry> entries;
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        const QString &base = it.key();
        const Group &group = it.value();
        RecordingEntry entry;
        entry.title = recordingDisplayName(base);
        entry.transcriptPath = transcriptPathInDirectory(dir, base);
        qint64 fallbackMs = 0;
        for (const QFileInfo &fi : {group.combined, group.manager, group.caller}) {
            if (fi.exists()) {
                fallbackMs = qMax(fallbackMs, fi.lastModified().toMSecsSinceEpoch());
            }
        }
        entry.startedAtMs = parseRecordingStartMs(base, fallbackMs);

        if (group.manager.exists() && group.caller.exists()) {
            entry.dualTrack = true;
            // Operator (manager/local) first, caller second.
            entry.audioPaths = {group.manager.absoluteFilePath(), group.caller.absoluteFilePath()};
            entry.primaryAudioPath = group.manager.absoluteFilePath();
        } else if (group.combined.exists()) {
            entry.audioPaths = {group.combined.absoluteFilePath()};
            entry.primaryAudioPath = group.combined.absoluteFilePath();
        } else if (group.manager.exists()) {
            entry.audioPaths = {group.manager.absoluteFilePath()};
            entry.primaryAudioPath = group.manager.absoluteFilePath();
        } else if (group.caller.exists()) {
            entry.audioPaths = {group.caller.absoluteFilePath()};
            entry.primaryAudioPath = group.caller.absoluteFilePath();
        } else {
            continue;
        }
        entries.append(entry);
    }

    std::sort(entries.begin(), entries.end(), [](const RecordingEntry &a, const RecordingEntry &b) {
        return a.startedAtMs > b.startedAtMs;
    });
    return entries;
}

bool tinyAsrAvailable()
{
#ifdef OSC_HAVE_TINYASR
    return true;
#else
    return false;
#endif
}

#ifdef OSC_HAVE_TINYASR
namespace {

double audioDurationSeconds(const QString &audioPath)
{
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffprobe.isEmpty()) {
        return -1.0;
    }
    QProcess probe;
    probe.start(ffprobe, {
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
        QStringLiteral("-of"), QStringLiteral("default=nw=1:nk=1"),
        audioPath,
    });
    if (!probe.waitForFinished(5000)) {
        probe.kill();
        return -1.0;
    }
    bool ok = false;
    const double duration = QString::fromUtf8(probe.readAllStandardOutput()).trimmed().toDouble(&ok);
    return ok ? duration : -1.0;
}

void drainPieces(tinyasr_file *file, QList<TinyAsrSegment> *segments)
{
    while (const char *json = tinyasr_file_next(file)) {
        const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(json));
        if (!doc.isArray()) {
            continue;
        }
        for (const QJsonValue &value : doc.array()) {
            const QJsonObject obj = value.toObject();
            const QString text = obj.value(QStringLiteral("text")).toString().trimmed();
            if (text.isEmpty()) {
                continue;
            }
            TinyAsrSegment seg;
            seg.text = text;
            seg.start = obj.value(QStringLiteral("start")).toDouble();
            seg.end = obj.value(QStringLiteral("end")).toDouble();
            segments->append(seg);
        }
    }
}

QString joinSegmentsText(const QList<TinyAsrSegment> &segments)
{
    QStringList words;
    for (const TinyAsrSegment &seg : segments) {
        words.append(seg.text);
    }
    return words.join(QLatin1Char(' ')).trimmed();
}

bool writeTextFile(const QString &path, const QString &text, QString *error)
{
    const QFileInfo pathInfo(path);
    if (!QDir().mkpath(pathInfo.absolutePath())) {
        if (error) {
            *error = QObject::tr("Не удалось создать папку %1").arg(pathInfo.absolutePath());
        }
        return false;
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QObject::tr("Не удалось открыть %1").arg(path);
        }
        return false;
    }
    out.write(text.toUtf8());
    if (!text.isEmpty() && !text.endsWith(QLatin1Char('\n'))) {
        out.write("\n");
    }
    out.close();
    return true;
}

QString mergeDialogue(const QList<TinyAsrSegment> &operatorSegs,
                      const QList<TinyAsrSegment> &callerSegs)
{
    struct Piece {
        TinyAsrSegment seg;
        int speaker; // 0 = operator, 1 = caller
    };
    QList<Piece> pieces;
    pieces.reserve(operatorSegs.size() + callerSegs.size());
    for (const TinyAsrSegment &seg : operatorSegs) {
        pieces.append({seg, 0});
    }
    for (const TinyAsrSegment &seg : callerSegs) {
        pieces.append({seg, 1});
    }
    std::sort(pieces.begin(), pieces.end(), [](const Piece &a, const Piece &b) {
        if (a.seg.start != b.seg.start) {
            return a.seg.start < b.seg.start;
        }
        return a.speaker < b.speaker;
    });

    const QString labels[2] = {QObject::tr("Оператор"), QObject::tr("Абонент")};
    QStringList lines;
    int currentSpeaker = -1;
    QString currentText;
    double lastEnd = 0.0;

    auto flush = [&]() {
        if (currentSpeaker >= 0 && !currentText.trimmed().isEmpty()) {
            lines.append(labels[currentSpeaker] + QStringLiteral(": ") + currentText.trimmed());
        }
        currentText.clear();
    };

    for (const Piece &piece : pieces) {
        const bool speakerChanged = piece.speaker != currentSpeaker;
        const bool longPause = !currentText.isEmpty() && piece.seg.start - lastEnd > 2.5;
        if (speakerChanged || longPause) {
            flush();
            currentSpeaker = piece.speaker;
        }
        if (!currentText.isEmpty()) {
            currentText += QLatin1Char(' ');
        }
        currentText += piece.seg.text;
        lastEnd = piece.seg.end;
    }
    flush();
    return lines.join(QLatin1Char('\n')).trimmed();
}

// Runs one file through an already-loaded model. The model is shared between
// parallel file tasks, so this function must not mutate it.
bool transcribeWithModels(const tinyasr_models *models,
                          const QString &audioPath,
                          const QString &language,
                          const std::function<void(double, float)> &progress,
                          QList<TinyAsrSegment> *segments,
                          QString *error,
                          std::atomic_bool *cancel)
{
    if (segments) {
        segments->clear();
    }
    const auto fail = [error, &audioPath](const QString &message) {
        if (error) {
            *error = message;
        }
        qCWarning(lcAsr).noquote() << "Transcription failed:" << audioPath << "-" << message;
        return false;
    };
    const auto isCancelled = [cancel]() { return cancel && cancel->load(); };
    if (isCancelled()) {
        return fail(QObject::tr("Отменено"));
    }

    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty()) {
        return fail(QObject::tr("Не найден ffmpeg — без него нельзя декодировать запись"));
    }
    if (!QFile::exists(audioPath)) {
        return fail(QObject::tr("Файл записи не найден: %1").arg(audioPath));
    }

    char errBuf[512] = {0};
    const QByteArray langUtf8 = language.toUtf8();
    tinyasr_file *file = tinyasr_file_new(models, langUtf8.constData(), 4, errBuf, sizeof(errBuf));
    if (!file) {
        return fail(QObject::tr("Не удалось создать распознавание (%1): %2")
                        .arg(language, QString::fromUtf8(errBuf)));
    }
    const auto releaseFile = [&file]() {
        if (file) {
            tinyasr_file_free(file);
            file = nullptr;
        }
    };

    const double totalSec = audioDurationSeconds(audioPath);
    qCInfo(lcAsr) << "Transcribing" << audioPath << "lang" << language
                  << "durationSec" << totalSec;

    QProcess decoder;
    decoder.setProcessChannelMode(QProcess::SeparateChannels);
    decoder.start(ffmpeg, {
        QStringLiteral("-nostdin"),
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), audioPath,
        QStringLiteral("-ar"), QStringLiteral("16000"),
        QStringLiteral("-ac"), QStringLiteral("1"),
        QStringLiteral("-f"), QStringLiteral("f32le"),
        QStringLiteral("pipe:1"),
    });
    if (!decoder.waitForStarted(5000)) {
        releaseFile();
        return fail(QObject::tr("Не удалось запустить ffmpeg"));
    }

    QByteArray pending;
    QList<TinyAsrSegment> collected;
    QByteArray decoderErr;

    auto processAvailable = [&]() -> bool {
        pending.append(decoder.readAllStandardOutput());
        const int completeBytes = (pending.size() / static_cast<int>(sizeof(float))) * static_cast<int>(sizeof(float));
        if (completeBytes <= 0) {
            return true;
        }
        const int sampleCount = completeBytes / static_cast<int>(sizeof(float));
        QVector<float> samples(sampleCount);
        memcpy(samples.data(), pending.constData(), static_cast<size_t>(completeBytes));
        pending.remove(0, completeBytes);

        constexpr int kChunk = 16000 * 5; // 5 s
        int offset = 0;
        while (offset < samples.size()) {
            if (isCancelled()) {
                return false;
            }
            const int n = qMin(kChunk, samples.size() - offset);
            tinyasr_file_push(file, samples.constData() + offset, static_cast<size_t>(n));
            offset += n;
            drainPieces(file, &collected);
            if (progress) {
                const double pos = tinyasr_file_position(file);
                const float fraction = totalSec > 0.05
                    ? static_cast<float>(qBound(0.0, pos / totalSec, 0.99))
                    : 0.0f;
                progress(pos, fraction);
            }
        }
        return true;
    };

    auto abortIfCancelled = [&]() -> bool {
        if (!isCancelled()) {
            return false;
        }
        decoder.kill();
        decoder.waitForFinished(1000);
        releaseFile();
        return true;
    };

    while (decoder.state() != QProcess::NotRunning) {
        if (abortIfCancelled()) {
            return false;
        }
        if (!decoder.waitForReadyRead(100)) {
            decoderErr.append(decoder.readAllStandardError());
        }
        if (!processAvailable() && abortIfCancelled()) {
            return false;
        }
    }
    if (abortIfCancelled()) {
        return false;
    }
    processAvailable();
    decoderErr.append(decoder.readAllStandardError());

    if (decoder.exitStatus() != QProcess::NormalExit || decoder.exitCode() != 0) {
        releaseFile();
        const QString rawErr = QString::fromUtf8(decoderErr).trimmed();
        if (rawErr.contains(QStringLiteral("Invalid data found"))
            || rawErr.contains(QStringLiteral("two consecutive MPEG"))
            || rawErr.contains(QStringLiteral("moov atom not found"))) {
            return fail(QObject::tr("Файл записи повреждён или не содержит аудио"));
        }
        return fail(QObject::tr("ffmpeg не смог декодировать запись: %1").arg(rawErr));
    }

    tinyasr_file_finish(file);
    drainPieces(file, &collected);
    releaseFile();

    if (progress) {
        progress(totalSec, 1.0f);
    }
    if (segments) {
        *segments = collected;
    }
    qCInfo(lcAsr).noquote() << "Transcription finished:" << audioPath
                            << "segments" << collected.size();
    return true;
}

bool pathLooksLikeCallerTrack(const QString &path)
{
    return path.endsWith(QStringLiteral("_caller.mp3"), Qt::CaseInsensitive)
           || path.endsWith(QStringLiteral("_caller.wav"), Qt::CaseInsensitive)
           || path.endsWith(QStringLiteral("_caller.m4a"), Qt::CaseInsensitive)
           || path.endsWith(QStringLiteral("_caller.ogg"), Qt::CaseInsensitive);
}

struct TrackTaskResult {
    QList<TinyAsrSegment> segments;
    QString error;
    bool ok = false;
};

struct BatchShared {
    const QList<TranscriptionJob> *jobs = nullptr;
    std::vector<TrackTaskResult> trackResults;
    std::vector<int> trackOffsets;
    std::vector<int> remaining;
    QMutex lock;
    QMutex emitLock;
    std::atomic_bool *cancel = nullptr;
    std::function<void(int, double, float)> emitProgress;
    std::function<void(int, const QString &, const QString &, const QString &)> emitFinished;
};

// One audio track decoded/transcribed on a QThreadPool thread. All tasks share
// the loaded model read-only, while each gets its own ffmpeg process and
// TinyASR file session.
class TrackTask final : public QRunnable {
public:
    TrackTask(const tinyasr_models *models, BatchShared *shared,
              int jobIndex, int trackIndex, QString audioPath, QString language)
        : m_models(models)
        , m_shared(shared)
        , m_jobIndex(jobIndex)
        , m_trackIndex(trackIndex)
        , m_audioPath(std::move(audioPath))
        , m_language(std::move(language))
    {
    }

    void run() override
    {
        const int trackCount = m_shared->jobs->at(m_jobIndex).audioPaths.size();
        const int resultIndex = m_shared->trackOffsets[m_jobIndex] + m_trackIndex;
        TrackTaskResult &result = m_shared->trackResults[resultIndex];

        const auto progress = [this, trackCount](double pos, float fraction) {
            if (!m_shared->emitProgress) {
                return;
            }
            const float overall = (static_cast<float>(m_trackIndex) + fraction)
                                  / static_cast<float>(qMax(1, trackCount));
            m_shared->emitProgress(m_jobIndex, pos, overall);
        };

        result.ok = transcribeWithModels(m_models, m_audioPath, m_language, progress,
                                         &result.segments, &result.error, m_shared->cancel);
        if (m_shared->cancel && m_shared->cancel->load()) {
            result.ok = false;
            result.error = QObject::tr("Отменено");
        }

        bool jobDone = false;
        {
            QMutexLocker locker(&m_shared->lock);
            jobDone = --m_shared->remaining[m_jobIndex] == 0;
        }
        if (!jobDone || (m_shared->cancel && m_shared->cancel->load())) {
            return;
        }

        // All tracks of this job are complete; assemble its final transcript.
        const TranscriptionJob &job = m_shared->jobs->at(m_jobIndex);
        const int trackCountNow = job.audioPaths.size();
        const int offset = m_shared->trackOffsets[m_jobIndex];
        QString text;
        QString error;
        bool ok = true;

        if (trackCountNow >= 2) {
            QList<TinyAsrSegment> operatorSegs;
            QList<TinyAsrSegment> callerSegs;
            for (int track = 0; track < trackCountNow; ++track) {
                const TrackTaskResult &tr = m_shared->trackResults[offset + track];
                if (!tr.ok) {
                    ok = false;
                    error = tr.error;
                    break;
                }
                if (pathLooksLikeCallerTrack(job.audioPaths.at(track)) || track == 1) {
                    callerSegs = tr.segments;
                } else {
                    operatorSegs = tr.segments;
                }
            }
            if (ok) {
                text = mergeDialogue(operatorSegs, callerSegs);
            }
        } else if (trackCountNow == 1) {
            const TrackTaskResult &tr = m_shared->trackResults[offset];
            ok = tr.ok;
            error = tr.error;
            if (ok) {
                text = joinSegmentsText(tr.segments);
            }
        }

        if (ok && !job.outputPath.isEmpty()) {
            writeTextFile(job.outputPath, text, &error);
            if (!error.isEmpty()) {
                ok = false;
                qCWarning(lcAsr).noquote() << "Failed to write transcript:"
                                           << job.outputPath << "-" << error;
            }
        }
        if (!ok && !error.isEmpty()) {
            qCWarning(lcAsr).noquote() << "Transcription job failed:"
                                       << job.audioPaths.join(QStringLiteral(", "))
                                       << "-" << error;
        }
        if (m_shared->emitFinished) {
            m_shared->emitFinished(m_jobIndex, job.outputPath,
                                   ok ? text : QString(), ok ? QString() : error);
        }
    }

private:
    const tinyasr_models *m_models = nullptr;
    BatchShared *m_shared = nullptr;
    int m_jobIndex = 0;
    int m_trackIndex = 0;
    QString m_audioPath;
    QString m_language;
};

} // namespace
#endif

bool transcribeRecordingSegments(const QString &audioPath,
                                 const QString &modelPath,
                                 const QString &vadPath,
                                 const QString &language,
                                 const std::function<void(double, float)> &progress,
                                 QList<TinyAsrSegment> *segments,
                                 QString *error,
                                 std::atomic_bool *cancel)
{
#ifdef OSC_HAVE_TINYASR
    const auto fail = [error](const QString &message) {
        if (error) {
            *error = message;
        }
        return false;
    };
    if (cancel && cancel->load()) {
        return fail(QObject::tr("Отменено"));
    }

    char errBuf[512] = {0};
    const QByteArray modelUtf8 = QFile::encodeName(modelPath);
    const QByteArray vadUtf8 = QFile::encodeName(vadPath);
    tinyasr_models *models = tinyasr_load_file(modelUtf8.constData(), vadUtf8.constData(),
                                               errBuf, sizeof(errBuf));
    if (!models) {
        return fail(QObject::tr("Не удалось загрузить модель TinyASR: %1")
                        .arg(QString::fromUtf8(errBuf)));
    }

    // Single-file path: use TinyASR's intra-file parallelism (scales up to ~4
    // threads; more gives no gain on its small matrix steps).
    const int ideal = QThread::idealThreadCount();
    tinyasr_set_threads(models, static_cast<uint32_t>(qBound(1, ideal, 4)));

    const bool ok = transcribeWithModels(models, audioPath, language, progress,
                                         segments, error, cancel);
    tinyasr_free(models);
    return ok;
#else
    Q_UNUSED(audioPath);
    Q_UNUSED(modelPath);
    Q_UNUSED(vadPath);
    Q_UNUSED(language);
    Q_UNUSED(progress);
    Q_UNUSED(segments);
    Q_UNUSED(cancel);
    if (error) {
        *error = QObject::tr("Сборка без поддержки TinyASR (нужен Rust/cargo при сборке)");
    }
    return false;
#endif
}

bool transcribeRecording(const QString &audioPath,
                         const QString &modelPath,
                         const QString &vadPath,
                         const QString &language,
                         const std::function<void(double, float)> &progress,
                         QString *text,
                         QString *error)
{
    QList<TinyAsrSegment> segments;
    if (!transcribeRecordingSegments(audioPath, modelPath, vadPath, language, progress,
                                     &segments, error, nullptr)) {
        return false;
    }
    if (text) {
        QStringList words;
        for (const TinyAsrSegment &segment : segments) {
            words.append(segment.text);
        }
        *text = words.join(QLatin1Char(' ')).trimmed();
    }
    return true;
}

TinyAsrBatchWorker::TinyAsrBatchWorker(QList<TranscriptionJob> jobs, QString modelPath,
                                       QString vadPath, QString language, QObject *parent)
    : QObject(parent)
    , m_jobs(std::move(jobs))
    , m_modelPath(std::move(modelPath))
    , m_vadPath(std::move(vadPath))
    , m_language(std::move(language))
{
}

void TinyAsrBatchWorker::run()
{
#ifdef OSC_HAVE_TINYASR
    if (m_jobs.isEmpty()) {
        emit batchFinished();
        return;
    }

    char errBuf[512] = {0};
    const QByteArray modelUtf8 = QFile::encodeName(m_modelPath);
    const QByteArray vadUtf8 = QFile::encodeName(m_vadPath);
    tinyasr_models *models = tinyasr_load_file(modelUtf8.constData(), vadUtf8.constData(),
                                               errBuf, sizeof(errBuf));
    if (!models) {
        const QString error = QObject::tr("Не удалось загрузить модель TinyASR: %1")
                                  .arg(QString::fromUtf8(errBuf));
        qCWarning(lcAsr).noquote() << "Failed to load TinyASR model:"
                                   << m_modelPath << "-" << error;
        for (int i = 0; i < m_jobs.size(); ++i) {
            emit fileFinished(i, m_jobs.at(i).outputPath, QString(), error);
        }
        emit batchFinished();
        return;
    }

    BatchShared shared;
    shared.jobs = &m_jobs;
    shared.cancel = &m_cancel;

    int totalTracks = 0;
    shared.trackOffsets.resize(m_jobs.size());
    shared.remaining.resize(m_jobs.size());
    for (int i = 0; i < m_jobs.size(); ++i) {
        const int tracks = m_jobs.at(i).audioPaths.size();
        shared.trackOffsets[i] = totalTracks;
        shared.remaining[i] = tracks;
        totalTracks += tracks;
    }
    shared.trackResults.resize(totalTracks);

    const int ideal = qMax(1, QThread::idealThreadCount());
    int threadsForModel = 1;
    int workerCount = qMin(totalTracks, ideal);
    if (totalTracks <= 1) {
        threadsForModel = qBound(1, ideal, 4);
        workerCount = 1;
    } else if (totalTracks == 2) {
        threadsForModel = qBound(1, ideal / 2, 2);
        workerCount = qMin(2, ideal);
    } else {
        // Batch mode: many single-threaded file workers saturate all cores and
        // scale linearly; TinyASR's internal pool would serialize parallel steps.
        threadsForModel = 1;
        workerCount = qMin(totalTracks, ideal);
    }
    tinyasr_set_threads(models, static_cast<uint32_t>(threadsForModel));
    qCInfo(lcAsr) << "Batch transcription:" << m_jobs.size() << "jobs,"
                  << totalTracks << "tracks," << workerCount << "workers,"
                  << threadsForModel << "internal threads";

    shared.emitProgress = [this, &shared](int jobIndex, double pos, float fraction) {
        QMutexLocker locker(&shared.emitLock);
        emit fileProgress(jobIndex, pos, fraction);
    };
    shared.emitFinished = [this, &shared](int jobIndex, const QString &outputPath,
                                          const QString &text, const QString &error) {
        if (m_cancel.load()) {
            return;
        }
        QMutexLocker locker(&shared.emitLock);
        emit fileFinished(jobIndex, outputPath, text, error);
    };

    QThreadPool pool;
    pool.setMaxThreadCount(workerCount);
    for (int i = 0; i < m_jobs.size(); ++i) {
        const TranscriptionJob &job = m_jobs.at(i);
        for (int track = 0; track < job.audioPaths.size(); ++track) {
            if (m_cancel.load()) {
                break;
            }
            pool.start(new TrackTask(models, &shared, i, track,
                                     job.audioPaths.at(track), m_language));
        }
    }
    pool.waitForDone();
    qCInfo(lcAsr) << "Batch transcription done";
    tinyasr_free(models);
    emit batchFinished();
#else
    for (int i = 0; i < m_jobs.size(); ++i) {
        emit fileFinished(i, m_jobs.at(i).outputPath, QString(),
                          QObject::tr("Сборка без поддержки TinyASR (нужен Rust/cargo при сборке)"));
    }
    emit batchFinished();
#endif
}

} // namespace itl
