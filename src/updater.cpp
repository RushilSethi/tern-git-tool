#include "updater.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QVersionNumber>

static const QString kOld = QStringLiteral(".tern-old");

// Runs a system tool to its end. Returns its error text, or nothing if it worked.
static QString tool(const QString &program, const QStringList &args, int *code = nullptr)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(program, args);
    if (!p.waitForStarted()) {
        if (code) *code = -1;
        return program + ": " + p.errorString();
    }
    p.closeWriteChannel();
    p.waitForFinished(-1);
    const bool ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    if (code) *code = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    if (ok)
        return {};
    const QString said = QString::fromLocal8Bit(p.readAll()).trimmed();
    return said.isEmpty() ? program + " failed" : said.right(1500);
}

Updater::Updater(QObject *parent, const QUrl &api) : QObject(parent), m_net(new QNetworkAccessManager(this)), m_api(api)
{
    m_net->setTransferTimeout(30000); // without any data, not in all
}

Updater::~Updater()
{
    if (m_thread) // never stop halfway through replacing files
        m_thread->wait();
}

Updater::Kind Updater::kind()
{
    const QString program = QCoreApplication::applicationFilePath();
#if defined(Q_OS_WIN)
    return QFile::exists(QFileInfo(program).path() + "/Qt6Core.dll") ? Folder : NoInstall;
#elif defined(Q_OS_MACOS)
    // A build folder has no copy of Qt inside the app; a download does.
    return QFile::exists(installRoot(Bundle, program) + "/Contents/Frameworks/QtCore.framework") ? Bundle : NoInstall;
#else
    static const bool package = tool("dpkg-query", {"-S", program}).isEmpty();
    return package ? Package : NoInstall;
#endif
}

QString Updater::installRoot(Kind kind, const QString &program)
{
    QDir dir = QFileInfo(program).dir();
    if (kind == Bundle) { // Tern.app/Contents/MacOS/Tern
        dir.cdUp();
        dir.cdUp();
    }
    return dir.absolutePath();
}

QString Updater::assetName()
{
#if defined(Q_OS_WIN)
    return "Tern-windows-x64.zip";
#elif defined(Q_OS_MACOS)
    return "Tern-mac.dmg";
#else
    return QSysInfo::buildCpuArchitecture() == "arm64" ? "Tern-linux-arm64.deb" : "Tern-linux-amd64.deb";
#endif
}

bool Updater::isNewer(const QString &version, const QString &than)
{
    return QVersionNumber::fromString(version).normalized() > QVersionNumber::fromString(than).normalized();
}

Updater::Release Updater::parseRelease(const QByteArray &json, const QString &asset)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    Release r;
    const QString tag = o["tag_name"].toString();
    r.version = tag.startsWith('v') ? tag.mid(1) : tag;
    r.page = QUrl(o["html_url"].toString());
    for (const QJsonValue &v : o["assets"].toArray()) {
        const QUrl url(v["browser_download_url"].toString());
        if (v["name"].toString() == asset) r.file = url;
        else if (v["name"].toString() == "SHA256SUMS.txt") r.sums = url;
    }
    return r;
}

QByteArray Updater::checksumFor(const QByteArray &sums, const QString &asset)
{
    for (const QByteArray &l : sums.split('\n')) {
        const QList<QByteArray> f = l.simplified().split(' ');
        if (f.size() == 2 && f[0].size() == 64 && (f[1] == asset.toUtf8() || f[1] == '*' + asset.toUtf8()))
            return f[0].toLower();
    }
    return {};
}

void Updater::get(const QUrl &url, std::function<void(const QByteArray &)> then)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Tern");
    m_reply = m_net->get(request);
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 all) {
        if (all > 1000000) emit progress(int(got * 100 / all));
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, then] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError)
            emit failed(tr("Could not reach the download site: %1").arg(r->errorString()));
        else
            then(r->readAll());
    });
}

void Updater::check()
{
    if (isBusy())
        return;
    get(m_api, [this](const QByteArray &json) {
        m_release = parseRelease(json, assetName());
        if (m_release.version.isEmpty())
            emit failed(tr("The download site gave an answer Tern does not understand."));
        else if (isNewer(m_release.version, QCoreApplication::applicationVersion()))
            emit found(m_release.version);
        else
            emit upToDate();
    });
}

void Updater::install()
{
    if (isBusy())
        return;
    if (!m_release.file.isValid() || !m_release.sums.isValid()) {
        emit failed(tr("Tern %1 has no download for this kind of computer.").arg(m_release.version));
        return;
    }
    get(m_release.sums, [this](const QByteArray &sums) {
        const QByteArray want = checksumFor(sums, assetName());
        get(m_release.file, [this, want](const QByteArray &data) {
            if (want.isEmpty() || QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() != want) {
                emit failed(tr("The download was damaged, so nothing was installed. Please try again."));
                return;
            }
            emit installing();
            auto error = std::make_shared<QString>();
            m_thread = QThread::create([data, error, name = assetName(), kind = kind(), program = QCoreApplication::applicationFilePath()] {
                QTemporaryDir dir;
                QFile f(dir.filePath(name));
                if (!dir.isValid() || !f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
                    *error = tr("Could not save the download: %1").arg(f.errorString());
                    return;
                }
                f.close();
                *error = installFile(kind, f.fileName(), program);
            });
            connect(m_thread, &QThread::finished, this, [this, error] {
                m_thread->deleteLater();
                m_thread = nullptr;
                if (error->isEmpty()) emit installed(m_release.version);
                else emit failed(*error);
            });
            m_thread->start();
        });
    });
}

QString Updater::installFile(Kind kind, const QString &file, const QString &program)
{
    if (kind == Package) {
        // apt replaces the old version in one go and keeps it if anything is wrong.
        const QStringList apt{"env", "DEBIAN_FRONTEND=noninteractive", "apt-get", "install", "-y", "--no-remove", file};
        QFile::setPermissions(QFileInfo(file).path(), QFile::permissions(QFileInfo(file).path()) | QFile::ReadOther | QFile::ExeOther);
        // Chromebooks allow this without a password; elsewhere the desktop asks for one.
        if (tool("sudo", {"-n", "true"}).isEmpty())
            return tool("sudo", QStringList{"-n"} + apt);
        int code = 0;
        const QString error = tool("pkexec", apt, &code);
        if (code == 126)
            return tr("The update was cancelled. Nothing was changed.");
        if (code == 127 || code == -1)
            return tr("Tern could not ask for your password here. Download the new version from the website, then run: sudo apt install ./%1").arg(QFileInfo(file).fileName());
        return error;
    }
    const QString root = installRoot(kind, program);
    if (kind == Bundle) {
        if (root.contains("/AppTranslocation/"))
            return tr("Move Tern to your Applications folder first, open it from there, and update again.");
        QTemporaryDir disk;
        if (const QString e = tool("/usr/bin/hdiutil", {"attach", "-nobrowse", "-readonly", "-quiet", "-mountpoint", disk.path(), file}); !e.isEmpty())
            return e;
        const QString e = replaceBundle(disk.filePath("Tern.app"), root);
        tool("/usr/bin/hdiutil", {"detach", "-quiet", "-force", disk.path()});
        return e;
    }
    if (kind == Folder) {
        QTemporaryDir unzipped;
        // Windows 10 and later come with tar, which reads zip files.
        if (const QString e = tool(QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot")) + "/System32/tar.exe",
                                   {"-xf", QDir::toNativeSeparators(file), "-C", QDir::toNativeSeparators(unzipped.path())}); !e.isEmpty())
            return e;
        return replaceFiles(unzipped.filePath("Tern"), root);
    }
    return tr("This copy of Tern cannot update itself.");
}

QString Updater::replaceBundle(const QString &from, const QString &app)
{
    // Copied beside the old one first, so the swap itself is two quick renames.
    const QString fresh = app + ".new", old = app + kOld;
    QDir(fresh).removeRecursively();
    QDir(old).removeRecursively();
    if (const QString e = tool("/usr/bin/ditto", {from, fresh}); !e.isEmpty()) {
        QDir(fresh).removeRecursively();
        return tr("Could not write next to %1. Is it in a folder you can change?\n%2").arg(app, e);
    }
    if (const QString e = tool("/usr/bin/codesign", {"--verify", "--deep", "--strict", fresh}); !e.isEmpty()) {
        QDir(fresh).removeRecursively();
        return e;
    }
    if (!QDir().rename(app, old)) {
        QDir(fresh).removeRecursively();
        return tr("Could not replace %1.").arg(app);
    }
    if (!QDir().rename(fresh, app)) {
        QDir().rename(old, app);
        return tr("Could not replace %1. The old version is still in place.").arg(app);
    }
    QDir(old).removeRecursively();
    return {};
}

static bool sameContent(const QString &a, const QString &b)
{
    QFile x(a), y(b);
    return x.size() == y.size() && x.open(QIODevice::ReadOnly) && y.open(QIODevice::ReadOnly) && x.readAll() == y.readAll();
}

// Only changed files are written. Windows will not overwrite a program in use
// but does let it be renamed, so old files step aside and are removed later.
QString Updater::replaceFiles(const QString &from, const QString &to)
{
    const QDir source(from), target(to);
    if (!source.exists("Tern.exe"))
        return tr("The download does not contain Tern.");
    QStringList aside, added;
    QString error;
    for (QDirIterator it(from, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext() && error.isEmpty();) {
        const QString path = source.relativeFilePath(it.next()), file = target.filePath(path);
        if (QFile::exists(file)) {
            if (sameContent(source.filePath(path), file))
                continue;
            QFile::remove(file + kOld);
            if (!QFile::rename(file, file + kOld)) {
                error = tr("Could not replace %1.").arg(QDir::toNativeSeparators(file));
                break;
            }
            aside << file;
        }
        QDir().mkpath(QFileInfo(file).path());
        added << file;
        if (!QFile::copy(source.filePath(path), file))
            error = tr("Could not write %1.").arg(QDir::toNativeSeparators(file));
    }
    if (error.isEmpty())
        return {};
    for (const QString &f : added) QFile::remove(f);
    for (const QString &f : aside) QFile::rename(f + kOld, f);
    return error + ' ' + tr("The old version is still in place.");
}

void Updater::removeLeftovers(const QString &dir)
{
    QStringList old;
    for (QDirIterator it(dir, {'*' + kOld}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();)
        old << it.next();
    for (const QString &f : old) QFile::remove(f);
}
