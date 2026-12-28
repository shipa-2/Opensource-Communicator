#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

class QSettings;

namespace itl {

struct CallHistoryEntry {
    QString peer;
    QString displayName;
    QString direction;
    qint64 startedAtMs = 0;
    qint64 connectedAtMs = 0;
    qint64 endedAtMs = 0;
    int durationSec = 0;
    bool answered = false;
    QString result;
    QString transferTo; // display name or peer when result == "transferred"
    QString employeeInfo; // сотрудник домена для вкладки «Звонки компании»
    QString fromAddr; // нормализованный From/FromExt
    QString toAddr;   // нормализованный To/ToExt
    bool isInnerCall = false; // CallType == inner с сервера
    QString localRecordingPath; // локальный файл записи для вкладки «Записи»
};

class UserDataStore : public QObject {
    Q_OBJECT

public:
    explicit UserDataStore(QObject *parent = nullptr);

    void load();
    void save() const;
    void migrateFromSettings(QSettings &settings);

    QString noteForPeer(const QString &peer) const;
    void setNoteForPeer(const QString &peer, const QString &note);

    QString peerColorForPeer(const QString &peer) const;
    void setPeerColorForPeer(const QString &peer, const QString &color);
    QHash<QString, QString> peerColors() const;

    /// Base64 PNG (typically 140×140) for peer avatars received via IM.
    QString peerAvatarForPeer(const QString &peer) const;
    void setPeerAvatarForPeer(const QString &peer, const QString &base64Png);
    QHash<QString, QString> peerAvatars() const;

    QStringList oscPeers() const;
    void setOscPeers(const QStringList &peers);
    void addOscPeer(const QString &peer);

    qint64 recentCallTime(const QString &peer) const;
    void recordRecentCall(const QString &peer);

    void addCallHistoryEntry(const CallHistoryEntry &entry);
    QList<CallHistoryEntry> callHistory() const;

    static QString cacheFilePath();

private:
    void ensureLoaded() const;

    mutable bool m_loaded = false;
    QHash<QString, QString> m_notes;
    QHash<QString, QString> m_peerColors;
    QHash<QString, QString> m_peerAvatars;
    QStringList m_oscPeers;
    QHash<QString, qint64> m_recentCalls;
    QList<CallHistoryEntry> m_callHistory;
};

} // namespace itl
