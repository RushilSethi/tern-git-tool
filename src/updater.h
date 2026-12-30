#pragma once
#include <QObject>
#include <QUrl>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QThread;

// Finds a newer release and installs it over this copy. Only Tern's own files
// are replaced: settings and save points live elsewhere and are not touched.
class Updater : public QObject {
    Q_OBJECT
public:
    enum Kind {
        NoInstall, // built from source, say: only point to the download
        Package,   // Linux, installed from the .deb
        Bundle,    // Tern.app on a Mac
        Folder     // the unzipped folder on Windows
    };
    struct Release { QString version; QUrl file, sums, page; };
    static constexpr auto kPage = "https://github.com/RushilSethi/tern-git-tool/releases/latest";

    explicit Updater(QObject *parent = nullptr, const QUrl &api = QUrl("https://api.github.com/repos/RushilSethi/tern-git-tool/releases/latest"));
    ~Updater() override;
    void check();
    void install(); // the release that was found
    bool isInstalling() const { return m_thread; }
    bool isBusy() const { return m_reply || m_thread; }
    const Release &release() const { return m_release; }

    static Kind kind();
    static QString assetName(); // the download for this system
    static bool isNewer(const QString &version, const QString &than);
    static Release parseRelease(const QByteArray &json, const QString &asset);
    static QByteArray checksumFor(const QByteArray &sums, const QString &asset); // lower-case hex, or empty
    // Each returns what went wrong, or nothing.
    static QString installFile(Kind kind, const QString &file, const QString &program);
    static QString replaceFiles(const QString &from, const QString &to);
    static QString replaceBundle(const QString &from, const QString &app);
    static void removeLeftovers(const QString &dir); // files that were in use during an update
    static QString installRoot(Kind kind, const QString &program);
signals:
    void found(const QString &version);
    void upToDate();
    void progress(int percent);
    void installing();
    void installed(const QString &version);
    void failed(const QString &why);
private:
    void get(const QUrl &url, std::function<void(const QByteArray &)> then);
    QNetworkAccessManager *m_net;
    QNetworkReply *m_reply = nullptr;
    QThread *m_thread = nullptr;
    QUrl m_api;
    Release m_release;
};
