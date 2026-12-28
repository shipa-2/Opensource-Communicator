#include "TinyAsrModels.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#include <zlib.h>

namespace itl {

namespace {

constexpr const char *kBaseUrl = "https://huggingface.co/TelegramMessenger/TinyASR/resolve/main/models/";
constexpr qint64 kMinModelBytes = 1024 * 1024;
constexpr qint64 kMinVadBytes = 200 * 1024;

} // namespace

QList<TinyAsrPack> tinyAsrPacks()
{
    return {
        {QStringLiteral("en-ru-uk"), QStringLiteral("Русский + English + Українська"), {QStringLiteral("ru"), QStringLiteral("en"), QStringLiteral("uk")}},
        {QStringLiteral("en-es-it-pt"), QStringLiteral("English + Español + Italiano + Português"), {QStringLiteral("en"), QStringLiteral("es"), QStringLiteral("it"), QStringLiteral("pt")}},
        {QStringLiteral("pl-cs-sk"), QStringLiteral("Polski + Čeština + Slovenčina"), {QStringLiteral("pl"), QStringLiteral("cs"), QStringLiteral("sk")}},
        {QStringLiteral("fr-de"), QStringLiteral("Français + Deutsch"), {QStringLiteral("fr"), QStringLiteral("de")}},
        {QStringLiteral("tr-az"), QStringLiteral("Türkçe + Azərbaycan"), {QStringLiteral("tr"), QStringLiteral("az")}},
        {QStringLiteral("zh"), QStringLiteral("中文"), {QStringLiteral("zh")}},
        {QStringLiteral("ja"), QStringLiteral("日本語"), {QStringLiteral("ja")}},
        {QStringLiteral("ko"), QStringLiteral("한국어"), {QStringLiteral("ko")}},
        {QStringLiteral("ar"), QStringLiteral("العربية"), {QStringLiteral("ar")}},
        {QStringLiteral("hi-mr-ur"), QStringLiteral("हिन्दी + मराठी + اردو"), {QStringLiteral("hi"), QStringLiteral("mr"), QStringLiteral("ur")}},
        {QStringLiteral("id-ms"), QStringLiteral("Bahasa Indonesia + Melayu"), {QStringLiteral("id"), QStringLiteral("ms")}},
        {QStringLiteral("vi"), QStringLiteral("Tiếng Việt"), {QStringLiteral("vi")}},
        {QStringLiteral("th-lo"), QStringLiteral("ไทย + ລາວ"), {QStringLiteral("th"), QStringLiteral("lo")}},
        {QStringLiteral("nl-sv-no-da-is-af"), QStringLiteral("Nederlands + Svenska + Norsk + Dansk + Íslenska + Afrikaans"), {QStringLiteral("nl"), QStringLiteral("sv"), QStringLiteral("no"), QStringLiteral("da"), QStringLiteral("is"), QStringLiteral("af")}},
        {QStringLiteral("bg-sr-hr-bs-sl-mk"), QStringLiteral("Български + Српски + Hrvatski + Bosanski + Slovenščina + Македонски"), {QStringLiteral("bg"), QStringLiteral("sr"), QStringLiteral("hr"), QStringLiteral("bs"), QStringLiteral("sl"), QStringLiteral("mk")}},
        {QStringLiteral("el"), QStringLiteral("Ελληνικά"), {QStringLiteral("el")}},
        {QStringLiteral("he"), QStringLiteral("עברית"), {QStringLiteral("he")}},
        {QStringLiteral("fa"), QStringLiteral("فارسی"), {QStringLiteral("fa")}},
        {QStringLiteral("en-fa"), QStringLiteral("English + فارسی"), {QStringLiteral("en"), QStringLiteral("fa")}},
        {QStringLiteral("uz"), QStringLiteral("Oʻzbekcha"), {QStringLiteral("uz")}},
        {QStringLiteral("kk-ky"), QStringLiteral("Қазақша + Кыргызча"), {QStringLiteral("kk"), QStringLiteral("ky")}},
        {QStringLiteral("ro-sq"), QStringLiteral("Română + Shqip"), {QStringLiteral("ro"), QStringLiteral("sq")}},
        {QStringLiteral("hu-fi-et"), QStringLiteral("Magyar + Suomi + Eesti"), {QStringLiteral("hu"), QStringLiteral("fi"), QStringLiteral("et")}},
        {QStringLiteral("lt-lv"), QStringLiteral("Lietuvių + Latviešu"), {QStringLiteral("lt"), QStringLiteral("lv")}},
        {QStringLiteral("ka-hy"), QStringLiteral("ქართული + Հայերեն"), {QStringLiteral("ka"), QStringLiteral("hy")}},
        {QStringLiteral("ta-te-kn-ml"), QStringLiteral("தமிழ் + తెలుగు + ಕನ್ನಡ + മലയാളം"), {QStringLiteral("ta"), QStringLiteral("te"), QStringLiteral("kn"), QStringLiteral("ml")}},
        {QStringLiteral("gu-bn-pa-si-or-as"), QStringLiteral("ગુજરાતી + বাংলা + ਪੰਜਾਬੀ + සිංහල + ଓଡ଼ିଆ + অসমীয়া"), {QStringLiteral("gu"), QStringLiteral("bn"), QStringLiteral("pa"), QStringLiteral("si"), QStringLiteral("or"), QStringLiteral("as")}},
        {QStringLiteral("yue"), QStringLiteral("粵語"), {QStringLiteral("yue")}},
        {QStringLiteral("tk"), QStringLiteral("Türkmençe"), {QStringLiteral("tk")}},
        {QStringLiteral("tt-ba"), QStringLiteral("Татарча + Башҡортса"), {QStringLiteral("tt"), QStringLiteral("ba")}},
        {QStringLiteral("mn"), QStringLiteral("Монгол"), {QStringLiteral("mn")}},
        {QStringLiteral("my"), QStringLiteral("မြန်မာ"), {QStringLiteral("my")}},
        {QStringLiteral("tg"), QStringLiteral("Тоҷикӣ"), {QStringLiteral("tg")}},
        {QStringLiteral("ku"), QStringLiteral("Kurdî"), {QStringLiteral("ku")}},
        {QStringLiteral("am"), QStringLiteral("አማርኛ"), {QStringLiteral("am")}},
        {QStringLiteral("be"), QStringLiteral("Беларуская"), {QStringLiteral("be")}},
        {QStringLiteral("bn"), QStringLiteral("বাংলা"), {QStringLiteral("bn")}},
    };
}

QString tinyAsrLanguageLabel(const QString &code)
{
    if (code == QLatin1String("ru")) return QStringLiteral("Русский");
    if (code == QLatin1String("en")) return QStringLiteral("English");
    if (code == QLatin1String("uk")) return QStringLiteral("Українська");
    if (code == QLatin1String("es")) return QStringLiteral("Español");
    if (code == QLatin1String("it")) return QStringLiteral("Italiano");
    if (code == QLatin1String("pt")) return QStringLiteral("Português");
    if (code == QLatin1String("de")) return QStringLiteral("Deutsch");
    if (code == QLatin1String("fr")) return QStringLiteral("Français");
    if (code == QLatin1String("zh")) return QStringLiteral("中文");
    if (code == QLatin1String("ja")) return QStringLiteral("日本語");
    if (code == QLatin1String("ko")) return QStringLiteral("한국어");
    return code;
}

TinyAsrModelManager::TinyAsrModelManager(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
{
}

QString TinyAsrModelManager::modelsDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + QStringLiteral("/tinyasr");
}

QString TinyAsrModelManager::modelPath(const QString &packId)
{
    return modelsDirectory() + QLatin1Char('/') + packId + QStringLiteral(".tzf");
}

QString TinyAsrModelManager::vadPath()
{
    return modelsDirectory() + QStringLiteral("/silero_vad.onnx");
}

QString TinyAsrModelManager::paraPath()
{
    return modelsDirectory() + QStringLiteral("/tinypar.tpar");
}

bool TinyAsrModelManager::isPackReady(const QString &packId) const
{
    const QFileInfo model(modelPath(packId));
    const QFileInfo vad(vadPath());
    return model.exists() && model.size() >= kMinModelBytes
           && vad.exists() && vad.size() >= kMinVadBytes;
}

void TinyAsrModelManager::downloadPack(const QString &packId)
{
    if (m_reply) {
        return;
    }
    if (packId.isEmpty()) {
        emit downloadFinished(false, tr("Модель не выбрана"));
        return;
    }

    QDir().mkpath(modelsDirectory());
    m_tasks.clear();

    if (!QFileInfo::exists(modelPath(packId)) || QFileInfo(modelPath(packId)).size() < kMinModelBytes) {
        DownloadTask model;
        model.url = QUrl(QString::fromLatin1(kBaseUrl) + packId + QStringLiteral(".tzf.gz"));
        model.gzPath = modelPath(packId) + QStringLiteral(".gz.part");
        model.finalPath = modelPath(packId);
        model.label = packId + QStringLiteral(".tzf.gz");
        m_tasks.append(model);
    }
    if (!QFileInfo::exists(vadPath()) || QFileInfo(vadPath()).size() < kMinVadBytes) {
        DownloadTask vad;
        vad.url = QUrl(QString::fromLatin1(kBaseUrl) + QStringLiteral("silero_vad.onnx.gz"));
        vad.gzPath = vadPath() + QStringLiteral(".gz.part");
        vad.finalPath = vadPath();
        vad.label = QStringLiteral("silero_vad.onnx.gz");
        m_tasks.append(vad);
    }

    if (m_tasks.isEmpty()) {
        emit downloadFinished(true, {});
        return;
    }
    startNext();
}

void TinyAsrModelManager::startNext()
{
    if (m_tasks.isEmpty()) {
        emit statusChanged(tr("Модель загружена"));
        emit downloadFinished(true, {});
        return;
    }

    const DownloadTask task = m_tasks.takeFirst();
    m_currentLabel = task.label;
    emit statusChanged(tr("Скачивание %1...").arg(task.label));

    QNetworkRequest request(task.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setRawHeader("User-Agent", "opensource-communicator");

    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        emit progressChanged(received, total);
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, task]() {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        if (!reply) {
            return;
        }
        const QNetworkReply::NetworkError err = reply->error();
        const QString errText = reply->errorString();
        reply->deleteLater();

        if (err != QNetworkReply::NoError) {
            QFile::remove(task.gzPath);
            finishCurrent(false, tr("Ошибка загрузки %1: %2").arg(task.label, errText));
            return;
        }

        QSaveFile out(task.gzPath);
        if (!out.open(QIODevice::WriteOnly)) {
            finishCurrent(false, tr("Не удалось открыть %1").arg(task.gzPath));
            return;
        }
        out.write(reply->readAll());
        if (!out.commit()) {
            finishCurrent(false, tr("Не удалось сохранить %1").arg(task.gzPath));
            return;
        }

        emit statusChanged(tr("Распаковка %1...").arg(task.label));
        QString decompressError;
        if (!gunzipFile(task.gzPath, task.finalPath, &decompressError)) {
            QFile::remove(task.gzPath);
            finishCurrent(false, tr("Ошибка распаковки %1: %2").arg(task.label, decompressError));
            return;
        }
        QFile::remove(task.gzPath);
        startNext();
    });
}

void TinyAsrModelManager::finishCurrent(bool ok, const QString &error)
{
    m_tasks.clear();
    emit downloadFinished(ok, error);
}

bool TinyAsrModelManager::gunzipFile(const QString &gzPath, const QString &outPath, QString *error)
{
    const QByteArray inPath = QFile::encodeName(gzPath);
    gzFile in = gzopen(inPath.constData(), "rb");
    if (!in) {
        if (error) *error = QStringLiteral("gzopen failed");
        return false;
    }

    QSaveFile out(outPath);
    if (!out.open(QIODevice::WriteOnly)) {
        gzclose(in);
        if (error) *error = QStringLiteral("cannot open output file");
        return false;
    }

    char buffer[65536];
    int n = 0;
    while ((n = gzread(in, buffer, sizeof(buffer))) > 0) {
        if (out.write(buffer, n) != n) {
            gzclose(in);
            out.cancelWriting();
            if (error) *error = QStringLiteral("write failed");
            return false;
        }
    }
    int gzErrNum = 0;
    const char *gzErrMsg = (n < 0) ? gzerror(in, &gzErrNum) : nullptr;
    const QString gzErrText = gzErrMsg ? QString::fromUtf8(gzErrMsg) : QStringLiteral("read failed");
    gzclose(in);
    if (n < 0) {
        out.cancelWriting();
        if (error) *error = gzErrText;
        return false;
    }
    if (!out.commit()) {
        if (error) *error = QStringLiteral("cannot save output file");
        return false;
    }
    return true;
}

} // namespace itl
