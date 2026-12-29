#pragma once

#include "asr/TinyAsrTranscriber.h"

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QThread;

namespace itl {
class TinyAsrModelManager;
class TinyAsrBatchWorker;
class CommunicatorClient;
}

class TranscriptionSettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit TranscriptionSettingsDialog(QWidget *parent = nullptr);

private slots:
    void onPackChanged();
    void onDownloadClicked();
    void updateModelStatus();
    void updateControls();

private:
    itl::TinyAsrModelManager *m_models = nullptr;
    QComboBox *m_packCombo = nullptr;
    QComboBox *m_langCombo = nullptr;
    QCheckBox *m_autoAfterCallCheck = nullptr;
    QLabel *m_modelStatusLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_downloadBtn = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QProgressBar *m_progress = nullptr;
};

class TranscriptionDialog : public QDialog {
    Q_OBJECT

public:
    explicit TranscriptionDialog(itl::CommunicatorClient *client, QWidget *parent = nullptr,
                                 const QStringList &preselectFiles = {},
                                 bool selectAll = false, bool autoStart = false);
    ~TranscriptionDialog() override;

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void refreshFileList();
    void onStartClicked();
    void onStopClicked();
    void onFileSelectionChanged();

private:
    void updateControls();
    void updateProgressRows();
    QList<int> selectedRecordingIndexes() const;
    QList<itl::RecordingEntry> selectedRecordings() const;
    QString currentPackId() const;
    QString currentLanguage(const QString &packId) const;
    bool currentModelReady() const;
    void stopWorkerThread();

    itl::CommunicatorClient *m_client = nullptr;
    itl::TinyAsrModelManager *m_models = nullptr;
    QString m_directory;
    QList<itl::RecordingEntry> m_recordings;

    QLabel *m_dirLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_statusLabel = nullptr;
    QTreeWidget *m_recordingsTree = nullptr;
    QPlainTextEdit *m_preview = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_startBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;

    QThread *m_thread = nullptr;
    itl::TinyAsrBatchWorker *m_worker = nullptr;
    bool m_running = false;
    bool m_stopRequested = false;
    bool m_closeRequested = false;
    int m_completedJobs = 0;
    int m_totalJobs = 0;
    QVector<int> m_jobRowIndexes;
    QVector<float> m_jobFractions;
    QVector<int> m_jobStates; // 0 pending, 1 running, 2 done, 3 error
};
