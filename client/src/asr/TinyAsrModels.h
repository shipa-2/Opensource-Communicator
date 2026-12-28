#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

namespace itl {

struct TinyAsrPack {
    QString id;
    QString title;
    QStringList languages;
};

QList<TinyAsrPack> tinyAsrPacks();
QString tinyAsrLanguageLabel(const QString &code);

// Downloads TinyASR language packs and the shared Silero VAD model from
// HuggingFace (TelegramMessenger/TinyASR) into the app data directory.
class TinyAsrModelManager : public QObject {
    Q_OBJECT

public:
    explicit TinyAsrModelManager(QObject *parent = nullptr);

    static QString modelsDirectory();
    static QString modelPath(const QString &packId);
    static QString vadPath();
    static QString paraPath();

    static bool isPackReady(const QString &packId);
    void downloadPack(const QString &packId);
    bool isBusy() const { return m_reply != nullptr; }

signals:
    void statusChanged(const QString &status);
    void progressChanged(qint64 received, qint64 total);
    void downloadFinished(bool ok, const QString &error);

private:
    struct DownloadTask {
        QUrl url;
        QString gzPath;
        QString finalPath;
        QString label;
    };

    void startNext();
    void finishCurrent(bool ok, const QString &error = {});
    static bool gunzipFile(const QString &gzPath, const QString &outPath, QString *error);

    QNetworkAccessManager *m_network = nullptr;
    QNetworkReply *m_reply = nullptr;
    QList<DownloadTask> m_tasks;
    QString m_currentLabel;
};

} // namespace itl
