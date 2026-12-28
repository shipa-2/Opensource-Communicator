#pragma once

#include "asr/TinyAsrTranscriber.h"

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

class QCloseEvent;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QThread;

namespace itl {
class TinyAsrModelManager;
class TinyAsrBatchWorker;
class CommunicatorClient;
}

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
    void onPackChanged();
    void onDownloadClicked();
    void onTranscribeClicked();
    void requestStopTranscription();
    void onFileSelectionChanged();

private:
    void updateModelStatus();
    void updateControls();
    QList<itl::RecordingEntry> selectedRecordings() const;
    void stopWorkerThread();

    itl::CommunicatorClient *m_client = nullptr;
    itl::TinyAsrModelManager *m_models = nullptr;
    QString m_directory;
    QList<itl::RecordingEntry> m_recordings;

    QLabel *m_dirLabel = nullptr;
    QComboBox *m_packCombo = nullptr;
    QComboBox *m_langCombo = nullptr;
    QLabel *m_modelStatusLabel = nullptr;
    QPushButton *m_downloadBtn = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_statusLabel = nullptr;
    QListWidget *m_filesList = nullptr;
    QPlainTextEdit *m_preview = nullptr;
    QPushButton *m_transcribeBtn = nullptr;
    QPushButton *m_closeBtn = nullptr;

    QThread *m_thread = nullptr;
    itl::TinyAsrBatchWorker *m_worker = nullptr;
    bool m_running = false;
    bool m_stopRequested = false;
    bool m_closeRequested = false;
    int m_completedJobs = 0;
    int m_totalJobs = 0;
    QVector<float> m_jobFractions;
};
