#include "crashlog.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QSysInfo>
#include <csignal>
#include <cstdio>
#include <cstring>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#include <unistd.h>
#define TERN_BACKTRACE
#endif

namespace crashlog {
static QString previous;
static FILE *file = nullptr;
static QtMessageHandler qtHandler = nullptr;
static constexpr auto kFatal = "Tern stopped: ";

static void message(QtMsgType type, const QMessageLogContext &context, const QString &text)
{
    static int lines = 0;
    // The last words before Qt gives up, such as a lost display connection, matter most.
    if (file && (++lines < 500 || type >= QtCriticalMsg)) {
        std::fprintf(file, "%s\n", text.toUtf8().constData());
        std::fflush(file);
    }
    if (qtHandler) qtHandler(type, context, text);
}

extern "C" {
static void stopped(int signal)
{
    std::signal(signal, SIG_DFL);
    if (file) {
#ifdef TERN_BACKTRACE
        char line[] = "Tern stopped: signal 00\n";
        line[21] = char('0' + signal / 10 % 10);
        line[22] = char('0' + signal % 10);
        const int fd = fileno(file);
        [[maybe_unused]] auto n = ::write(fd, line, sizeof line - 1);
        void *frames[60];
        backtrace_symbols_fd(frames, backtrace(frames, 60), fd);
#else
        std::fprintf(file, "%ssignal %d\n", kFatal, signal);
        std::fflush(file);
#endif
    }
    std::raise(signal);
}
}

void start()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    const QString path = dir + "/last-run.log";
    if (QFile f(path); f.open(QIODevice::ReadOnly)) {
        const QString log = QString::fromUtf8(f.read(200000));
        for (const char *sign : {kFatal, "connection broke", "connection experienced a fatal error"})
            if (log.contains(QLatin1String(sign))) previous = log;
    }
    file = std::fopen(QFile::encodeName(path).constData(), "w");
    if (file) {
        std::fprintf(file, "Tern %s, Qt %s, %s, %s, %s, %s\n", TERN_VERSION, qVersion(), qPrintable(QSysInfo::prettyProductName()),
                     qPrintable(QSysInfo::currentCpuArchitecture()), qPrintable(QGuiApplication::platformName()),
                     qPrintable(QDateTime::currentDateTime().toString(Qt::ISODate)));
        std::fflush(file);
    }
    qtHandler = qInstallMessageHandler(message);
#ifdef TERN_BACKTRACE
    void *warm[1];
    backtrace(warm, 1); // loads what it needs now, not in the middle of a crash
#endif
    for (int s : {SIGSEGV, SIGABRT, SIGFPE, SIGILL
#ifndef Q_OS_WIN
                  , SIGBUS, SIGTRAP
#endif
         })
        std::signal(s, stopped);
}

QString lastCrash() { return previous; }
}
