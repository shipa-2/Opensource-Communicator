#pragma once

#include "ContactRowWidget.h"
#include "asr/TinyAsrTranscriber.h"

#include <QHash>
#include <QMainWindow>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

namespace itl {
struct CallHistoryEntry;
}

class PresenceSelector;
class QLabel;
class QButtonGroup;
class QDragEnterEvent;
class QDropEvent;
class QShowEvent;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMimeData;
class QPushButton;
class QTabBar;
class QStackedWidget;
class QJsonObject;
class QAction;
class QMenu;
class QTimer;
class QThread;
class QLabel;
class QResizeEvent;

class CallWindow;
class ChatDialog;
class ContactRowWidget;
class DialKeypadWidget;
class ProfileAvatarWidget;
class SettingsDialog;
class TranscriptionDialog;

namespace itl {
class CommunicatorClient;
class CallManager;
class MessageNotifyPlayer;
class P2pVideoManager;
class ScreenCapture;
class VideoCapture;
}

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(itl::CommunicatorClient *client, itl::CallManager *calls, QWidget *parent = nullptr);
    ~MainWindow() override;
    void refreshTheme();
    void refreshWallpaper();
    void handleIncomingTelUri(const QString &uri);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onLogin();
    void onLogout();
    void startSession();
    void beginSessionWithCurrentCredentials();
    void onSettings();
    void onHelp();
    void onAddContact();
    void onImportContacts();
    void onConference();
    void onDial();
    void onCallFromRow(const QString &peer);
    void onVideoCallFromRow(const QString &peer);
    void onChatFromRow(const QString &peer);
    void onIncomingChatMessage(const QString &peer, const QString &text, bool incoming, const QDateTime &timestamp);
    void onNotesFromRow(const QString &peer);
    void onHistoryItemActivated(QListWidgetItem *item);
    void onDeleteContactFromRow(const QString &peer);
    void onExportContactFromRow(const QString &peer);
    void onHangup();
    void onHold();
    void onCallDtmf(const QString &digit);
    void onTransfer();
    void onAnswer();
    void onPresenceChanged(int index);
    void onSearchChanged(const QString &text);
    void onContactSelected();
    void onHistorySelected();
    void onStatusMessage(const QString &message);
    void onContactUpdated(const QString &peer, const QString &name, const QString &presence);
    void onCallEvent(const QString &leg, const QString &what, const QJsonObject &payload);
    void onCallStateChanged(const QString &leg, const QString &state, const QString &detail);
    void onContactsLoaded(const QJsonObject &contacts);
    void onAddressBookChanged();
    void onServerHistoryLoaded(int requestId, const QJsonObject &response);
    void onFilterChanged(int id);
    void onHistoryDirChanged(int id);
    void onRecordingsSearchChanged(const QString &text);
    void onRecordingsMatchChanged(int id);
    void onHistoryScopeChanged(int id);
    void onHistoryPeriodClicked();
    void onHistorySearchChanged(const QString &text);
    void onCallNotesChanged(const QString &peer, const QString &text);
    void onProfileAvatarChanged();

private:
    enum class ContactSortMode { All, Recent, External };
    enum class HistoryDir { All, Incoming, Missed, Outgoing };
    enum class HistoryPeriod { Today, Week, Month, AllTime };
    enum class HistoryScope { Mine, Company, Internal, Recordings };
    enum class RecordingsMatchMode { Root, Exact };

    struct ContactEntry {
        QString name;
        QString ext;
        QString presence;
        QString login;
        QString phone;
        QString personalPhone;
        bool isSelf = false;
        bool isCustom = false;
    };

    void setOnlineUi(bool online);
    void rebuildContactList();
    void addOrUpdateContactRow(const QString &peer);
    QVector<ContactRowWidget::CallNumber> callNumbersForPeer(const QString &peer) const;
    void updateSelfHeader();
    void mergeCustomContacts();
    void refreshColorAdvertisementPeers();
    void syncSelfOscShareProfile();
    bool contactMatchesSender(const QString &contactPeer, const ContactEntry &entry, const QString &sender) const;
    void applyPeerColorForPeer(const QString &peer, const QString &color);
    void applyPeerAvatarForPeer(const QString &peer, const QPixmap &avatar);
    void refreshAllContactPeerColors();
    void refreshAllContactPeerAvatars();
    bool useServerContacts() const;
    void setupDragDrop();
    void registerDropTarget(QWidget *widget);
    bool canAcceptDrag(const QMimeData *mimeData) const;
    bool handleDroppedMimeData(const QMimeData *mimeData, bool notify);
    void applyTelUriToDial(const QString &raw);
    int importContactsFromPath(const QString &path, bool notify, bool fromDrop = false);
    int importContactsFromText(const QString &text, bool isVcard, bool notify, bool fromDrop = false);
    int addImportedContact(const QString &name, const QString &phone, const QString &ext);
    bool shouldInterceptTelPaste(QObject *focusWidget) const;
    bool isTelUri(const QString &text) const;
    QString selectedPeer() const;
    QString resolvePeer(QString input) const;
    QString displayNameForPeer(const QString &peer) const;
    QString detailForPeer(const QString &peer) const;
    bool matchesSearch(const QString &peer) const;
    bool matchesFilterMode(const QString &peer) const;
    bool isSamePeer(const QString &a, const QString &b) const;
    ContactRowWidget *rowWidgetForPeer(const QString &peer) const;

    QString recordingNameForPeer(const QString &peer, const QString &fallbackDisplayName = {}) const;
    void loadCallNotes(const QString &peer);
    void recordCallForPeer(const QString &peer);
    void rebuildHistoryList();
    void rebuildRecordingsList();
    void appendRecordingsChunk(int generation);
    void refreshServerHistory();
    void prefetchCompanyHistory();
    void prefetchInternalHistory();
    void runHistorySelfTest();
    QJsonObject buildHistoryRequest(HistoryScope scope) const;
    QList<itl::CallHistoryEntry> currentHistoryEntries() const;
    QList<itl::CallHistoryEntry> recordingHistoryEntries() const;
    void openRecordingDialog(const QString &audioPath, bool autoStart = false);
    void enqueueBackgroundTranscription(const QString &audioPath);
    void maybeAutoTranscribeRecording(const QString &recordingPath);
    void startNextBackgroundTranscription();
    void openTranscriptionDialog(const QStringList &preselectFiles = {},
                                 bool selectAll = false, bool autoStart = false);
    bool historyEntryMatches(const itl::CallHistoryEntry &entry) const;
    void updateHistoryPeriodLabel();
    void applyLinkButtonStyle(QPushButton *button) const;
    void applyWallpaperOverlay(bool enabled);
    void updateFilterButtonStyles();
    void updateHistoryButtonStyles();
    void updateDialCallButtonStyle();
    void applyContactViewSettings();
    bool serverVideoUiAvailable() const;
    void updateUnreadIndicators();
    bool shouldNotifyForChatMessage(const QString &peer) const;
    void scheduleDemoOscDiscovery();
    void discoverDemoOscAdmin();
    void enterDemoInterface();
    void exitDemoInterface();
    void stopDemoCallSimulation();
    void cancelDemoIncomingCallRequest();
    void startDemoVoiceSimulation();
    void startDemoCallSimulation(const QString &peer, const QString &displayName, const QString &detail,
                                 bool videoCall = false);
    void startDemoVideoSimulation();
    void stopDemoVideoSimulation();
    void setDemoVideoSending(bool enabled);
    void setDemoVideoScreenSharing(bool enabled);
    void updateDemoVideoLocalFrame(const QImage &frame);
    void renderDemoRemoteVideoFrame();
    void startDemoIncomingCallSimulation(const QString &peer, const QString &displayName, const QString &detail);
    void beginCallTracking(const QString &leg, const QString &peer, const QString &displayName, bool incoming);
    void markCallConnected(const QString &leg);
    void finalizeCallHistory(const QString &leg, const QString &state, const QString &transferTo = {});
    void setupWaitingCallWindow();
    void closeWaitingCallWindow();
    void positionSecondCallWindow();
    void restoreActiveCallUi();
    void updateCallLegUi(const QString &leg, const QString &state, const QString &detail);
    CallWindow *callWindowForLeg(const QString &leg) const;
    QString callPeerForLeg(const QString &leg) const;
    QString oscPeerForCallPeer(const QString &peer) const;
    QString legForCallWindow(const CallWindow *window) const;
    bool secondLineSessionActive() const;
    bool hasActiveCallSession() const;
    void dismissDemoWaitingIncoming(const QString &historyState = QStringLiteral("no-answer"));
    bool demoSecondLineSlotBusy() const;
    bool secondLineWaitingUi() const;
    void resumeExternalMediaIfIdle();
    void enterCallPresence();
    void leaveCallPresence();
    bool usesOpenSourcePresence() const;
    static QString formatHistoryDuration(int seconds);
    static QString formatHistoryTime(qint64 ms);
    static QString formatHistoryWhen(qint64 ms);

    struct CallTracking {
        QString peer;
        QString displayName;
        bool incoming = false;
        qint64 startedAtMs = 0;
        qint64 connectedAtMs = 0;
    };

    itl::CommunicatorClient *m_client = nullptr;
    itl::CallManager *m_calls = nullptr;
    itl::MessageNotifyPlayer *m_messageNotify = nullptr;
    itl::P2pVideoManager *m_p2pVideo = nullptr;
    bool m_pendingP2pVideo = false;
    QString m_pendingP2pVideoLeg;
    CallWindow *m_callWindow = nullptr;
    CallWindow *m_waitingCallWindow = nullptr;
    ChatDialog *m_chatDialog = nullptr;
    QMenu *m_addMenu = nullptr;
    QMenu *m_viewMenu = nullptr;
    QAction *m_viewChatAction = nullptr;
    QAction *m_viewCallAction = nullptr;
    QAction *m_viewVideoAction = nullptr;

    QLabel *m_headerName = nullptr;
    ProfileAvatarWidget *m_headerAvatar = nullptr;
    PresenceSelector *m_presenceSelector = nullptr;
    QTabBar *m_tabBar = nullptr;
    QStackedWidget *m_tabStack = nullptr;
    QWidget *m_tabStrip = nullptr;
    QWidget *m_tabBaseLine = nullptr;
    QWidget *m_mainHeader = nullptr;
    QWidget *m_mainFooter = nullptr;
    QWidget *m_contactsPage = nullptr;
    QWidget *m_contactsToolbar = nullptr;
    QWidget *m_historyPage = nullptr;
    QWidget *m_historyToolbar = nullptr;
    QWidget *m_historyScopeBar = nullptr;
    QWidget *m_recordingsPage = nullptr;
    QWidget *m_recordingsToolbar = nullptr;
    QWidget *m_dialPage = nullptr;
    QMenuBar *m_menuBar = nullptr;
    QLabel *m_wallpaperBg = nullptr;
    bool m_wallpaperActive = false;
    QListWidget *m_contactsList = nullptr;
    QListWidget *m_historyList = nullptr;
    QListWidget *m_recordingsList = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLineEdit *m_dialInput = nullptr;
    DialKeypadWidget *m_dialKeypad = nullptr;
    QLineEdit *m_historySearchEdit = nullptr;
    QLineEdit *m_recordingsSearchEdit = nullptr;
    QPushButton *m_dialCallBtn = nullptr;
    QPushButton *m_historyPeriodBtn = nullptr;
    QLabel *m_recordingsFoundLabel = nullptr;
    QButtonGroup *m_filterGroup = nullptr;
    QButtonGroup *m_historyDirGroup = nullptr;
    QButtonGroup *m_historyScopeGroup = nullptr;
    QButtonGroup *m_recordingsMatchGroup = nullptr;

    QHash<QString, ContactEntry> m_contacts;
    QHash<QString, QListWidgetItem *> m_contactItems;
    QString m_selfPeer;
    QString m_selfName;
    QString m_activeIncomingLeg;
    QString m_activeLeg;
    QString m_heldLeg;
    QString m_presenceBeforeCall;
    bool m_callPresenceActive = false;
    bool m_onHold = false;
    bool m_online = false;
    bool m_demoMode = false;
    ContactSortMode m_sortMode = ContactSortMode::All;
    HistoryDir m_historyDir = HistoryDir::All;
    HistoryPeriod m_historyPeriod = HistoryPeriod::Week;
    HistoryScope m_historyScope = HistoryScope::Mine;
    RecordingsMatchMode m_recordingsMatchMode = RecordingsMatchMode::Root;
    QString m_historySearch;
    QString m_recordingsSearch;
    QList<itl::RecordingEntry> m_recordingsCache;
    QList<itl::RecordingEntry> m_recordingsPending;
    int m_recordingsPendingIndex = 0;
    int m_recordingsBuildGeneration = 0;
    QString m_recordingsCacheDirectory;
    QString m_recordingsBuiltDirectory;
    QString m_recordingsBuiltSearch;
    RecordingsMatchMode m_recordingsBuiltMatchMode = RecordingsMatchMode::Root;
    qint64 m_recordingsCacheDirMtimeMs = -1;
    qint64 m_recordingsBuiltDirMtimeMs = -1;
    QHash<QString, QString> m_transcriptTextCache;
    QHash<QString, QSet<QString>> m_transcriptExactWords;
    QHash<QString, QSet<QString>> m_transcriptRootWords;
    bool m_recordingsCacheValid = false;
    bool m_recordingsBuiltValid = false;
    QThread *m_bgTranscribeThread = nullptr;
    itl::TinyAsrBatchWorker *m_bgTranscribeWorker = nullptr;
    QStringList m_bgTranscribeQueue;
    QString m_bgTranscribeCurrentPath;
    QHash<QString, CallTracking> m_callTracking;
    QString m_demoCallLeg;
    QTimer *m_demoVoiceTimer = nullptr;
    QTimer *m_demoIncomingCallTimer = nullptr;
    QString m_demoIncomingCallPeer;
    QTimer *m_demoOscDiscoverTimer = nullptr;
    itl::VideoCapture *m_demoVideoCapture = nullptr;
    itl::ScreenCapture *m_demoScreenCapture = nullptr;
    QTimer *m_demoVideoTimer = nullptr;
    QByteArray m_demoCameraId;
    QString m_demoScreenName;
    bool m_demoVideoCall = false;
    bool m_demoVideoSending = false;
    bool m_demoScreenSharing = false;
    bool m_demoVideoBlur = false;
    int m_demoVideoFrameIndex = 0;
    QPointer<TranscriptionDialog> m_transcriptionDialog;
    QPointer<SettingsDialog> m_settingsDialog;
    bool m_demoVoiceActive = false;
    QList<itl::CallHistoryEntry> m_demoCallHistory;
    QList<itl::CallHistoryEntry> m_serverHistory;
    QList<itl::CallHistoryEntry> m_companyHistory;
    QList<itl::CallHistoryEntry> m_internalHistory;
    QList<itl::CallHistoryEntry> m_historySearchResults;
    int m_historyRequestId = -1;
    int m_companyHistoryRequestId = -1;
    int m_internalHistoryRequestId = -1;
    int m_historySearchRequestId = -1;
    HistoryScope m_historyRequestScope = HistoryScope::Mine;
    bool m_historyLoading = false;
    bool m_companyHistoryLoading = false;
    bool m_internalHistoryLoading = false;
    bool m_historySearchLoading = false;
};
