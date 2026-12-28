#include "TranscriptionDialog.h"

#include "asr/TinyAsrModels.h"
#include "protocol/CommunicatorClient.h"
#include "settings/AppSettings.h"
#include "ui/StyleHelper.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

namespace {
bool recordingHasTranscript(const itl::RecordingEntry &entry)
{
    // An existing .txt means the recording was already processed. Empty files
    // are valid results for recordings without recognizable speech.
    return !entry.transcriptPath.isEmpty() && QFileInfo::exists(entry.transcriptPath);
}
} // namespace

TranscriptionDialog::TranscriptionDialog(itl::CommunicatorClient *client, QWidget *parent,
                                         const QStringList &preselectFiles,
                                         bool selectAll, bool autoStart)
    : QDialog(parent)
    , m_client(client)
    , m_models(new itl::TinyAsrModelManager(this))
{
    setWindowTitle(tr("Расшифровка записей"));
    setObjectName(QStringLiteral("transcriptionDialog"));
    // Background tool window: never block the communicator (calls, chat, main window).
    setModal(false);
    setWindowModality(Qt::NonModal);
    resize(640, 580);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    m_directory = m_client->appSettings().recordingDirectory();
    if (m_directory.trimmed().isEmpty()) {
        m_directory = itl::AppSettings::defaultRecordingDirectory();
    }

    auto *dirRow = new QHBoxLayout;
    m_dirLabel = new QLabel(tr("Папка записей: %1").arg(QDir::toNativeSeparators(m_directory)));
    m_dirLabel->setWordWrap(true);
    dirRow->addWidget(m_dirLabel, 1);
    auto *refreshBtn = new QPushButton(tr("Обновить"));
    dirRow->addWidget(refreshBtn);
    layout->addLayout(dirRow);

    auto *modelRow = new QHBoxLayout;
    modelRow->addWidget(new QLabel(tr("Модель:")));
    m_packCombo = new QComboBox;
    for (const itl::TinyAsrPack &pack : itl::tinyAsrPacks()) {
        m_packCombo->addItem(pack.title, pack.id);
    }
    modelRow->addWidget(m_packCombo, 1);
    modelRow->addWidget(new QLabel(tr("Язык:")));
    m_langCombo = new QComboBox;
    m_langCombo->setMinimumWidth(120);
    modelRow->addWidget(m_langCombo);
    layout->addLayout(modelRow);

    auto *modelStatusRow = new QHBoxLayout;
    m_modelStatusLabel = new QLabel;
    m_modelStatusLabel->setWordWrap(true);
    modelStatusRow->addWidget(m_modelStatusLabel, 1);
    m_downloadBtn = new QPushButton(tr("Скачать модель"));
    modelStatusRow->addWidget(m_downloadBtn);
    layout->addLayout(modelStatusRow);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setTextVisible(false);
    m_progress->hide();
    layout->addWidget(m_progress);

    m_statusLabel = new QLabel;
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    auto *contentRow = new QHBoxLayout;
    m_filesList = new QListWidget;
    m_filesList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    contentRow->addWidget(m_filesList, 1);

    m_preview = new QPlainTextEdit;
    m_preview->setReadOnly(true);
    m_preview->setPlaceholderText(tr("Текст расшифровки появится здесь"));
    contentRow->addWidget(m_preview, 1);
    layout->addLayout(contentRow, 1);

    auto *buttonsRow = new QHBoxLayout;
    buttonsRow->addStretch(1);
    m_transcribeBtn = new QPushButton(tr("Расшифровать выбранные"));
    m_closeBtn = new QPushButton(tr("Закрыть"));
    buttonsRow->addWidget(m_transcribeBtn);
    buttonsRow->addWidget(m_closeBtn);
    layout->addLayout(buttonsRow);

    QSettings settings;
    const QString savedPack = settings.value(QStringLiteral("asrModelId")).toString();
    if (!savedPack.isEmpty()) {
        const int index = m_packCombo->findData(savedPack);
        if (index >= 0) {
            m_packCombo->setCurrentIndex(index);
        }
    }
    const QString savedLang = settings.value(QStringLiteral("asrLanguage")).toString();

    const auto populateLanguages = [this]() {
        const QString packId = m_packCombo->currentData().toString();
        m_langCombo->clear();
        for (const itl::TinyAsrPack &pack : itl::tinyAsrPacks()) {
            if (pack.id == packId) {
                for (const QString &lang : pack.languages) {
                    m_langCombo->addItem(itl::tinyAsrLanguageLabel(lang), lang);
                }
                break;
            }
        }
    };
    populateLanguages();
    const int langIndex = m_langCombo->findData(savedLang);
    if (langIndex >= 0) {
        m_langCombo->setCurrentIndex(langIndex);
    }

    connect(refreshBtn, &QPushButton::clicked, this, &TranscriptionDialog::refreshFileList);
    connect(m_packCombo, &QComboBox::currentIndexChanged, this, &TranscriptionDialog::onPackChanged);
    connect(m_downloadBtn, &QPushButton::clicked, this, &TranscriptionDialog::onDownloadClicked);
    connect(m_transcribeBtn, &QPushButton::clicked, this, &TranscriptionDialog::onTranscribeClicked);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::close);
    connect(m_filesList, &QListWidget::itemSelectionChanged, this, &TranscriptionDialog::onFileSelectionChanged);
    connect(m_langCombo, &QComboBox::currentIndexChanged, this, [this]() {
        QSettings settings;
        settings.setValue(QStringLiteral("asrLanguage"), m_langCombo->currentData().toString());
    });

    connect(m_models, &itl::TinyAsrModelManager::statusChanged, this, [this](const QString &text) {
        m_statusLabel->setText(text);
    });
    connect(m_models, &itl::TinyAsrModelManager::progressChanged, this, [this](qint64 received, qint64 total) {
        m_progress->show();
        if (total > 0) {
            m_progress->setRange(0, 1000);
            m_progress->setValue(static_cast<int>((received * 1000) / total));
        } else {
            m_progress->setRange(0, 0);
        }
    });
    connect(m_models, &itl::TinyAsrModelManager::downloadFinished, this, [this](bool ok, const QString &error) {
        m_progress->hide();
        if (ok) {
            m_statusLabel->setText(tr("Модель сохранена в %1").arg(QDir::toNativeSeparators(itl::TinyAsrModelManager::modelsDirectory())));
        } else {
            m_statusLabel->setText(error);
        }
        updateModelStatus();
        updateControls();
    });

    refreshFileList();
    if (selectAll || !preselectFiles.isEmpty()) {
        m_filesList->clearSelection();
        for (int i = 0; i < m_filesList->count() && i < m_recordings.size(); ++i) {
            const itl::RecordingEntry &entry = m_recordings.at(i);
            // "Transcribe all" must only queue recordings that still lack a .txt;
            // otherwise every restart redoes already finished calls from the top.
            bool match = selectAll && !recordingHasTranscript(entry);
            if (!match && !selectAll) {
                for (const QString &path : entry.audioPaths) {
                    if (preselectFiles.contains(path)) {
                        match = true;
                        break;
                    }
                }
                if (!match && preselectFiles.contains(entry.primaryAudioPath)) {
                    match = true;
                }
            }
            if (match) {
                m_filesList->item(i)->setSelected(true);
            }
        }
        onFileSelectionChanged();
        if (selectAll && m_filesList->selectedItems().isEmpty()) {
            m_statusLabel->setText(tr("Все записи уже расшифрованы"));
        }
    }
    updateModelStatus();
    updateControls();

    if (autoStart && itl::tinyAsrAvailable()
        && !m_filesList->selectedItems().isEmpty()
        && m_models->isPackReady(m_packCombo->currentData().toString())) {
        QTimer::singleShot(0, this, [this]() { onTranscribeClicked(); });
    }

    itl::applyFormDialogStyle(this);
}

TranscriptionDialog::~TranscriptionDialog()
{
    stopWorkerThread();
}

void TranscriptionDialog::closeEvent(QCloseEvent *event)
{
    if (m_running) {
        // Closing while a job is active cancels it cooperatively and closes once the
        // worker has stopped; the rest of the app stays fully interactive meanwhile.
        m_closeRequested = true;
        m_stopRequested = false;
        if (m_worker) {
            m_worker->requestCancel();
        }
        m_statusLabel->setText(tr("Остановка расшифровки..."));
        updateControls();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void TranscriptionDialog::refreshFileList()
{
    m_filesList->clear();
    m_recordings.clear();
    const QDir dir(m_directory);
    if (!dir.exists()) {
        m_statusLabel->setText(tr("Папка записей не найдена: %1").arg(QDir::toNativeSeparators(m_directory)));
        updateControls();
        return;
    }

    m_recordings = itl::listRecordings(m_directory);
    for (int i = 0; i < m_recordings.size(); ++i) {
        const itl::RecordingEntry &entry = m_recordings.at(i);
        const bool transcribed = recordingHasTranscript(entry);
        auto *item = new QListWidgetItem;
        QString label = (transcribed ? QStringLiteral("✓ ") : QString()) + entry.title;
        if (entry.dualTrack) {
            label += tr("  [диалог: Оператор + Абонент]");
        }
        item->setText(label);
        item->setData(Qt::UserRole, entry.primaryAudioPath);
        QString tip = entry.audioPaths.join(QLatin1Char('\n'));
        if (transcribed) {
            tip += QStringLiteral("\n\n") + tr("Расшифровка: %1").arg(entry.transcriptPath);
        }
        item->setToolTip(tip);
        m_filesList->addItem(item);
    }
    if (m_filesList->count() == 0) {
        m_statusLabel->setText(tr("В папке записей пока нет аудиофайлов"));
    }
    updateControls();
}

void TranscriptionDialog::onPackChanged()
{
    const QString packId = m_packCombo->currentData().toString();
    m_langCombo->clear();
    for (const itl::TinyAsrPack &pack : itl::tinyAsrPacks()) {
        if (pack.id == packId) {
            for (const QString &lang : pack.languages) {
                m_langCombo->addItem(itl::tinyAsrLanguageLabel(lang), lang);
            }
            break;
        }
    }
    QSettings settings;
    settings.setValue(QStringLiteral("asrModelId"), packId);
    updateModelStatus();
    updateControls();
}

void TranscriptionDialog::updateModelStatus()
{
    const QString packId = m_packCombo->currentData().toString();
    if (m_models->isPackReady(packId)) {
        m_modelStatusLabel->setText(tr("Модель загружена (%1)").arg(QDir::toNativeSeparators(itl::TinyAsrModelManager::modelPath(packId))));
        m_downloadBtn->setText(tr("Проверить"));
    } else {
        m_modelStatusLabel->setText(tr("Модель не загружена (около 35 МБ, скачивается с HuggingFace)"));
        m_downloadBtn->setText(tr("Скачать модель"));
    }
    if (!itl::tinyAsrAvailable()) {
        m_modelStatusLabel->setText(tr("Эта сборка собрана без TinyASR (нужен Rust/cargo)"));
        m_downloadBtn->setEnabled(false);
    }
}

void TranscriptionDialog::updateControls()
{
    const QString packId = m_packCombo->currentData().toString();
    const bool ready = m_models->isPackReady(packId) && itl::tinyAsrAvailable();
    if (m_running) {
        m_transcribeBtn->setText(m_stopRequested
                                     ? tr("Остановка...")
                                     : tr("Остановить расшифровку"));
        m_transcribeBtn->setEnabled(!m_stopRequested);
    } else {
        m_transcribeBtn->setText(tr("Расшифровать выбранные"));
        m_transcribeBtn->setEnabled(ready && m_filesList->selectedItems().size() > 0);
    }
    m_downloadBtn->setEnabled(!m_running && !m_models->isBusy() && itl::tinyAsrAvailable());
    m_packCombo->setEnabled(!m_running && !m_models->isBusy());
    m_langCombo->setEnabled(!m_running && !m_models->isBusy());
    if (m_closeBtn) {
        m_closeBtn->setEnabled(true);
        m_closeBtn->setText(m_running ? tr("Остановить и закрыть") : tr("Закрыть"));
    }
}

void TranscriptionDialog::onDownloadClicked()
{
    const QString packId = m_packCombo->currentData().toString();
    if (!itl::tinyAsrAvailable()) {
        return;
    }
    if (m_models->isPackReady(packId)) {
        m_statusLabel->setText(tr("Модель уже загружена"));
        return;
    }
    m_statusLabel->setText(tr("Подготовка загрузки..."));
    m_progress->show();
    m_progress->setRange(0, 0);
    updateControls();
    m_models->downloadPack(packId);
}

QList<itl::RecordingEntry> TranscriptionDialog::selectedRecordings() const
{
    QList<itl::RecordingEntry> result;
    const QList<QListWidgetItem *> items = m_filesList->selectedItems();
    for (QListWidgetItem *item : items) {
        const QString primary = item->data(Qt::UserRole).toString();
        for (const itl::RecordingEntry &entry : m_recordings) {
            if (entry.primaryAudioPath == primary) {
                result.append(entry);
                break;
            }
        }
    }
    return result;
}

void TranscriptionDialog::onFileSelectionChanged()
{
    const QList<itl::RecordingEntry> entries = selectedRecordings();
    if (entries.size() == 1) {
        QFile file(entries.first().transcriptPath);
        if (file.open(QIODevice::ReadOnly)) {
            m_preview->setPlainText(QString::fromUtf8(file.readAll()));
        } else {
            m_preview->clear();
        }
    } else {
        m_preview->clear();
    }
    updateControls();
}

void TranscriptionDialog::requestStopTranscription()
{
    if (!m_running || m_stopRequested) {
        return;
    }
    m_stopRequested = true;
    if (m_worker) {
        m_worker->requestCancel();
    }
    m_statusLabel->setText(tr("Остановка расшифровки..."));
    updateControls();
}

void TranscriptionDialog::onTranscribeClicked()
{
    if (m_running) {
        requestStopTranscription();
        return;
    }
    QList<itl::RecordingEntry> entries;
    for (const itl::RecordingEntry &entry : selectedRecordings()) {
        if (!recordingHasTranscript(entry)) {
            entries.append(entry);
        }
    }
    if (entries.isEmpty()) {
        m_statusLabel->setText(tr("Выбранные записи уже расшифрованы — существующие .txt не перезаписываются"));
        return;
    }
    const QString packId = m_packCombo->currentData().toString();
    if (!m_models->isPackReady(packId)) {
        m_statusLabel->setText(tr("Сначала скачайте модель"));
        return;
    }
    const QString language = m_langCombo->currentData().toString();
    if (language.isEmpty()) {
        return;
    }

    QSettings settings;
    settings.setValue(QStringLiteral("asrModelId"), packId);
    settings.setValue(QStringLiteral("asrLanguage"), language);

    QList<itl::TranscriptionJob> jobs;
    for (const itl::RecordingEntry &entry : entries) {
        itl::TranscriptionJob job;
        job.audioPaths = entry.audioPaths;
        job.outputPath = entry.transcriptPath;
        jobs.append(job);
    }

    stopWorkerThread();
    m_closeRequested = false;
    m_stopRequested = false;
    m_completedJobs = 0;
    m_totalJobs = entries.size();
    m_jobFractions = QVector<float>(m_totalJobs, 0.0f);
    m_thread = new QThread(this);
    m_worker = new itl::TinyAsrBatchWorker(
        jobs,
        itl::TinyAsrModelManager::modelPath(packId),
        itl::TinyAsrModelManager::vadPath(),
        language);
    m_worker->moveToThread(m_thread);

    connect(m_thread, &QThread::started, m_worker, &itl::TinyAsrBatchWorker::run);
    connect(m_worker, &itl::TinyAsrBatchWorker::fileProgress, this,
            [this, entries](int index, double positionSec, float fraction) {
                if (m_stopRequested) {
                    return;
                }
                if (index >= 0 && index < m_jobFractions.size()) {
                    m_jobFractions[index] = qMax(m_jobFractions[index], qBound(0.0f, fraction, 0.99f));
                }
                float sum = 0.0f;
                for (float f : m_jobFractions) {
                    sum += f;
                }
                const float overall = m_totalJobs > 0
                    ? qBound(0.0f, sum / static_cast<float>(m_totalJobs), 0.999f)
                    : 0.0f;
                m_progress->show();
                m_progress->setRange(0, 1000);
                m_progress->setValue(static_cast<int>(overall * 1000));
                const QString title = index >= 0 && index < entries.size()
                    ? entries.at(index).title : QString();
                m_statusLabel->setText(tr("Расшифровано %1 из %2 · сейчас: %3 (%4 с)")
                                           .arg(m_completedJobs)
                                           .arg(m_totalJobs)
                                           .arg(title)
                                           .arg(positionSec, 0, 'f', 1));
            });
    connect(m_worker, &itl::TinyAsrBatchWorker::fileFinished, this,
            [this](int index, const QString &outputPath, const QString &text, const QString &error) {
                if (index >= 0 && index < m_jobFractions.size()) {
                    m_jobFractions[index] = 1.0f;
                }
                m_completedJobs = qMin(m_totalJobs, m_completedJobs + 1);
                if (!error.isEmpty()) {
                    m_statusLabel->setText(tr("Ошибка (%1 из %2): %3")
                                               .arg(m_completedJobs)
                                               .arg(m_totalJobs)
                                               .arg(error));
                    return;
                }
                m_preview->setPlainText(text);
                m_statusLabel->setText(tr("Готово %1 из %2: %3")
                                           .arg(m_completedJobs)
                                           .arg(m_totalJobs)
                                           .arg(QDir::toNativeSeparators(outputPath)));
            });
    connect(m_worker, &itl::TinyAsrBatchWorker::batchFinished, this, [this]() {
        m_running = false;
        m_progress->hide();
        if (m_thread) {
            QThread *thread = m_thread;
            m_thread = nullptr;
            connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->quit();
        }
        if (m_worker) {
            m_worker->deleteLater();
            m_worker = nullptr;
        }
        const bool stopped = m_stopRequested;
        refreshFileList();
        updateModelStatus();
        updateControls();
        if (stopped) {
            m_statusLabel->setText(tr("Расшифровка остановлена. Готовые файлы сохранены."));
        }
        m_stopRequested = false;
        if (m_closeRequested) {
            m_closeRequested = false;
            QTimer::singleShot(0, this, [this]() { close(); });
        }
    });

    m_running = true;
    m_progress->show();
    m_progress->setRange(0, 0);
    m_statusLabel->setText(tr("Запуск расшифровки..."));
    updateControls();
    // Low priority: audio/WebRTC and UI stay responsive while transcribing.
    m_thread->start(QThread::LowPriority);
}

void TranscriptionDialog::stopWorkerThread()
{
    if (m_worker) {
        m_worker->requestCancel();
    }
    if (m_thread) {
        if (m_thread->isRunning()) {
            m_thread->quit();
            if (!m_thread->wait(15000)) {
                // Last resort on app shutdown; normally cancellation stops ffmpeg/ASR quickly.
                m_thread->terminate();
                m_thread->wait(2000);
            }
        }
        delete m_thread;
        m_thread = nullptr;
    }
    if (m_worker) {
        delete m_worker;
        m_worker = nullptr;
    }
    m_running = false;
}
