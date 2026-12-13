#include "ClassApplog.h"
#include "ClassController.h"
#include "ClassSingleton.h"
#include "DockLog.h"
#include "MainWindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QSettings>
#include <QStyleFactory>
#include <QTextStream>
#include <QVBoxLayout>
#include <cstdio>
#include <signal.h>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif

// Global objects
MainWindow *mainWindow = nullptr; // Window: main window class
CAppLogHandler *applog = nullptr; // Application logging subsystem
ClassController controller {}; // Application-wide controller class

static bool batchMode = false; // Running a script from the command line (--batch), with no window

static void crashMessage(std::string e = "Oh, no!")
{
    // A batch run has nobody at the screen to dismiss a dialog, and a caller waiting for it to exit
    if (!batchMode)
        QMessageBox::critical(nullptr, "App crashed", QString::fromStdString(e) + "\n"
                              "Application has unexpectedly terminated. Please report this as a bug. "
                              "If you can also reproduce the issue, please provide the steps. Thank you!");
    qFatal("%s", e.c_str());
}

/*
 * Batch mode message handler: warnings and errors go to stderr. Info and debug messages are the GUI log's
 * progress reports (loading, each run started and stopped) and are dropped, so that the output is the script's.
 */
static void batchMsgHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    if ((type == QtWarningMsg) || (type == QtCriticalMsg) || (type == QtFatalMsg))
    {
        fprintf(stderr, "%s\n", qPrintable(msg));
        fflush(stderr);
    }
}

#ifdef Q_OS_WIN
/*
 * The application is built as a GUI program, which Windows starts without a console. A batch run whose output
 * was redirected (to a file or a pipe) already has its handles; one started from a console without redirection
 * writes to that console instead.
 */
static void attachParentConsole()
{
    const bool outMissing = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN;
    const bool errMissing = GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_UNKNOWN;
    if ((outMissing || errMissing) && AttachConsole(ATTACH_PARENT_PROCESS))
    {
        if (outMissing)
            freopen("CONOUT$", "w", stdout);
        if (errMissing)
            freopen("CONOUT$", "w", stderr);
    }
}
#endif

/*
 * Runs a script with no window: loads the chip (without the die images), evaluates the script, and exits.
 * The script's print() output goes to stdout; an uncaught exception is reported on stderr and gives exit code 1.
 * Relative paths in the script resolve against the working directory the application was started in.
 * Nothing is saved on the way out: the user data files are written only by the GUI, so a batch run never
 * changes them.
 */
static int runBatch(QJSEngine &scriptEngine, const QString &scriptArg)
{
#ifdef Q_OS_WIN
    attachParentConsole();
#endif
    qInstallMessageHandler(batchMsgHandler);

    const QString callerDir = QDir::currentPath(); // init() changes it to the resource folder
    const QString scriptPath = QDir(callerDir).absoluteFilePath(scriptArg);
    QFile scriptFile(scriptPath);
    if (!scriptFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        fprintf(stderr, "%s: %s\n", qPrintable(scriptPath), qPrintable(scriptFile.errorString()));
        return 1;
    }
    const QString program = QTextStream(&scriptFile).readAll();
    scriptFile.close();

    if (!::controller.init(&scriptEngine, true))
    {
        fprintf(stderr, "Error initializing the application\n");
        return 1;
    }
    QDir::setCurrent(callerDir);

    QObject::connect(&::controller.getScript(), &ClassScript::print, [](QString s)
    {
        fprintf(stdout, "%s\n", qPrintable(s));
        fflush(stdout);
    });

    // What the program writes to the trickbox's character port, which the Sim Monitor shows in the GUI, goes to
    // stdout too. The trickbox drops LF; a CR becomes the line end.
    QObject::connect(&::controller.getTrickbox(), QOverload<char>::of(&ClassTrickbox::echo), [](char c)
    {
        fputc((c == '\r') ? '\n' : c, stdout);
        fflush(stdout);
    });
    QObject::connect(&::controller.getTrickbox(), QOverload<QString>::of(&ClassTrickbox::echo), [](QString s)
    {
        fputs(qPrintable(s), stdout);
        fflush(stdout);
    });

    const QJSValue result = scriptEngine.evaluate(program, scriptPath);
    ::controller.stopSim();
    ::controller.getTrace().stop(); // A script that ends, or throws, with a trace running still leaves it complete
    if (result.isError())
    {
        fprintf(stderr, "%s:%d: %s\n", qPrintable(scriptPath), result.property("lineNumber").toInt(), qPrintable(result.toString()));
        return 1;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    int retCode = -1;
    // Handle faults that try..catch can't capture, by a low-level signal handler
    signal(SIGSEGV, [](int signum) { ::signal(signum, SIG_DFL); crashMessage(); });
    QApplication a(argc, argv);
    QJSEngine scriptEngine;
    scriptEngine.installExtensions(QJSEngine::AllExtensions);
    a.setStyle("windowsvista"); // Make the app style consistent across the Windows versions

    // Command line. parse() rather than process(), which on Windows would show an error or help as a dialog.
    QCommandLineParser parser;
    QCommandLineOption batchOption("batch", "Run a script with no window, then exit.", "script.js");
    parser.addOption(batchOption);
    parser.parse(QCoreApplication::arguments());
    batchMode = parser.isSet(batchOption);

    // Wrap the application code with an exception handler in release build
    // In debug build we want to catch problems within the running debugger
#ifdef QT_NO_DEBUG
    try
#endif // QT_NO_DEBUG
    {
        // Initialize core application attributes
        QCoreApplication::setOrganizationDomain("BaltazarStudios.com");
        QCoreApplication::setOrganizationName("Baltazar Studios, LLC");
        QCoreApplication::setApplicationName("Z80Explorer");

        // Initialize logging subsystem and register our handler
        QSettings settings;
        uint logOptions = settings.value("logOptions", LogOptions_Signal).toUInt();
        applog = &Singleton<CAppLogHandler>::Instance();
        applog->SetLogOptions(applog->GetLogOptions() | logOptions);

        if (batchMode)
            return runBatch(scriptEngine, parser.value(batchOption));

        // Install the message hook into the log window so we can use qDebug, etc.
        qInstallMessageHandler(appLogMsgHandler);

        // Create a temporary window that contains the log widget so we can observe init log messages
        QWidget *wndInit = new QWidget();
        QVBoxLayout *layout = new QVBoxLayout(wndInit);
        DockLog *logWindow = new DockLog(wndInit);
        layout->addWidget(logWindow);
#ifdef QT_NO_DEBUG
        wndInit->setWindowState(Qt::WindowMaximized);
#endif // QT_NO_DEBUG
        wndInit->show();

        // Initialize the controller object outside the constructor
        if (::controller.init(&scriptEngine))
        {
            wndInit->hide(); // Hide the initialization log window

            // Create, show and run main application window
            mainWindow = new MainWindow(nullptr, logWindow, &scriptEngine);
            mainWindow->show();
            retCode = a.exec();
            ::controller.stopServers();
            delete mainWindow;
        }
        else
        {
            QMessageBox::critical(0, "Error", "Error initializing the application!");
        }
        delete wndInit;
    }
#ifdef QT_NO_DEBUG
    catch (std::exception &e)
    {
        crashMessage(e.what());
    }
    catch (...)
    {
        crashMessage();
    }
#endif // QT_NO_DEBUG

    return retCode;
}
