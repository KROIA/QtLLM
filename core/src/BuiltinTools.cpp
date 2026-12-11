#include "BuiltinTools.h"
#include "Client.h"
#include "ChatDockWidget.h"
#include "FileToolbox.h"
#include "InterviewTool.h"
#include "Tool.h"
#include "ToolResult.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QScreen>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <memory>

namespace QtLLM
{

using namespace Internal;

namespace
{

// A person may take long to answer; the async tools' default 5 minute
// timeout would close a dialog the user is still working in.
const int kUserWaitTimeoutMs = 24 * 60 * 60 * 1000;

QJsonObject dialogCancelled()
{
    return QJsonObject{{"status", "cancelled"},
                       {"message", "user cancelled the dialog"}};
}

// Opens `dialog` without a nested event loop (window-modal to its parent) and
// deletes it once closed. A call dropped meanwhile (turn cancelled, timeout,
// client destroyed) closes it. A dialog destroyed unanswered - its parent was
// deleted - finishes the call with `destroyedResult`.
void openForTool(QDialog* dialog, const ToolCompletion& done,
                 const QJsonObject& destroyedResult)
{
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // finish() counts only once: after an answer this does nothing.
    QObject::connect(dialog, &QObject::destroyed, [done, destroyedResult]() {
        done.finish(destroyedResult);
    });
    QPointer<QDialog> guard(dialog);
    done.onCancelled([guard]() {
        if (guard)
            guard->reject();
    });
    dialog->open();
}

// ---------------------------------------------------------------- FileDialog

void registerFileDialog(Client* client, QWidget* dialogParent)
{
    Tool tool;
    tool.setName("file_dialog")
        .setDescription(
            "Show the user a native file dialog and return the chosen path(s). "
            "Use this whenever a file or folder on the user's machine is needed — "
            "never guess paths. 'filter' uses Qt syntax, e.g. "
            "\"Images (*.png *.jpg);;All files (*.*)\".")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "File dialog"))
        .setGroup("Dialogs")
        .setStatusText("Waiting for file selection…")
        .addEnumParameter("mode",
                          {"openFile", "openFiles", "saveFile", "selectFolder"},
                          "Dialog type: open one file, open several, choose a "
                          "save target, or pick a folder.", true)
        .addParameter("title", "string", "Dialog window title.", false)
        .addParameter("startPath", "string",
                      "Directory (or preselected file for saveFile) the dialog "
                      "starts in. Defaults to the user's home directory.", false)
        .addParameter("filter", "string",
                      "File type filter in Qt syntax; ignored for selectFolder.",
                      false)
        .setTimeoutMs(kUserWaitTimeoutMs);

    QPointer<QWidget> parent(dialogParent);
    client->registerAsyncTool(tool, [parent](const QJsonObject& args, ToolCompletion done) {
        const QString mode   = args["mode"].toString();
        const QString title  = args.value("title").toString(
                                   QStringLiteral("Select"));
        const QString start  = args.value("startPath").toString(QDir::homePath());
        const QString filter = args.value("filter").toString();

        if (mode != "openFile" && mode != "openFiles" && mode != "saveFile"
            && mode != "selectFolder") {
            done.finish(toolError("invalid value for 'mode'",
                                  {{"allowed_values", QJsonArray{"openFile", "openFiles",
                                                                 "saveFile", "selectFolder"}}}));
            return;
        }

        QFileDialog* dialog = new QFileDialog(parent, title, start,
                                              mode == "selectFolder" ? QString() : filter);
        if (mode == "openFile") {
            dialog->setFileMode(QFileDialog::ExistingFile);
        } else if (mode == "openFiles") {
            dialog->setFileMode(QFileDialog::ExistingFiles);
        } else if (mode == "saveFile") {
            dialog->setFileMode(QFileDialog::AnyFile);
            dialog->setAcceptMode(QFileDialog::AcceptSave);
        } else {
            dialog->setFileMode(QFileDialog::Directory);
            dialog->setOption(QFileDialog::ShowDirsOnly);
        }
        QObject::connect(dialog, &QDialog::finished, dialog, [dialog, mode, done](int result) {
            const QStringList paths = dialog->selectedFiles();
            if (result != QDialog::Accepted || paths.isEmpty())
                done.finish(dialogCancelled());
            else if (mode == "openFiles")
                done.finish(toolOk({{"paths", QJsonArray::fromStringList(paths)}}));
            else
                done.finish(toolOk({{"path", paths.first()}}));
        });
        openForTool(dialog, done, dialogCancelled());
    });
}

// ---------------------------------------------------------------- MessageBox

void registerMessageBox(Client* client, QWidget* dialogParent)
{
    Tool tool;
    tool.setName("show_message")
        .setDescription(
            "Show the user a message box. type 'info' and 'warning' just display "
            "the message; type 'question' asks a yes/no question and returns the "
            "answer. For decisions with more than two options use "
            "ask_user_question instead (if available).")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Message box"))
        .setGroup("Dialogs")
        .setStatusText("Waiting for user confirmation…")
        .addEnumParameter("type", {"info", "warning", "question"},
                          "Kind of message box.", true)
        .addParameter("message", "string", "The text to show.", true)
        .addParameter("title", "string", "Window title.", false)
        .setTimeoutMs(kUserWaitTimeoutMs);

    QPointer<QWidget> parent(dialogParent);
    client->registerAsyncTool(tool, [parent](const QJsonObject& args, ToolCompletion done) {
        const QString type    = args["type"].toString().toLower();
        const QString message = args["message"].toString();
        const QString title   = args.value("title").toString(
                                    QStringLiteral("Assistant"));
        const bool question   = (type == "question");

        QMessageBox* box = new QMessageBox(
            question ? QMessageBox::Question
                     : type == "warning" ? QMessageBox::Warning : QMessageBox::Information,
            title, message,
            question ? QMessageBox::Yes | QMessageBox::No
                     : QMessageBox::StandardButtons(QMessageBox::Ok),
            parent);
        QObject::connect(box, &QDialog::finished, box, [box, question, done](int) {
            if (!question) {
                done.finish(toolOk());
                return;
            }
            const bool yes = box->standardButton(box->clickedButton()) == QMessageBox::Yes;
            done.finish(toolOk({{"answer", yes ? "yes" : "no"}}));
        });
        openForTool(box, done, question ? dialogCancelled() : toolOk());
    });
}

// ---------------------------------------------------------------- ColorPicker

void registerColorPicker(Client* client, QWidget* dialogParent)
{
    Tool tool;
    tool.setName("pick_color")
        .setDescription(
            "Let the user pick a color with the system color dialog. Returns the "
            "chosen color as hex string plus RGB components. When you mention the "
            "result in your reply, write the hex code (e.g. #ff8800) — the chat "
            "renders a colored rectangle next to it automatically, so do not "
            "describe the color in words or list RGB numbers.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Color picker"))
        .setGroup("Dialogs")
        .setStatusText("Waiting for color selection…")
        .addParameter("initialColor", "string",
                      "Preselected color, e.g. \"#ff8800\" or \"red\".", false)
        .addParameter("title", "string", "Dialog window title.", false)
        .setTimeoutMs(kUserWaitTimeoutMs);

    QPointer<QWidget> parent(dialogParent);
    client->registerAsyncTool(tool, [parent](const QJsonObject& args, ToolCompletion done) {
        QColor initial(args.value("initialColor").toString());
        if (!initial.isValid())
            initial = Qt::white;

        QColorDialog* dialog = new QColorDialog(initial, parent);
        dialog->setWindowTitle(args.value("title").toString(QCoreApplication::translate("QtLLM::BuiltinTools", "Select color")));
        QObject::connect(dialog, &QDialog::finished, dialog, [dialog, done](int result) {
            const QColor color = dialog->selectedColor();
            if (result != QDialog::Accepted || !color.isValid()) {
                done.finish(dialogCancelled());
                return;
            }
            done.finish(toolOk({{"hex", color.name()},
                                {"r", color.red()},
                                {"g", color.green()},
                                {"b", color.blue()}}));
        });
        openForTool(dialog, done, dialogCancelled());
    });
}

// ------------------------------------------------------------------ Clipboard

void registerClipboardRead(Client* client)
{
    Tool tool;
    tool.setName("clipboard_read")
        .setDescription(
            "Read the current text content of the system clipboard. Returns an "
            "empty string when the clipboard is empty or holds no text.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Read clipboard"))
        .setGroup("Clipboard")
        .setStatusText("Reading clipboard…");

    client->registerTool(tool, [](const QJsonObject&) -> QJsonObject {
        QClipboard* clipboard = QApplication::clipboard();
        if (!clipboard)
            return toolError("no clipboard available");
        return toolOk({{"text", clipboard->text()}});
    });
}

void registerClipboardWrite(Client* client)
{
    Tool tool;
    tool.setName("clipboard_write")
        .setDescription("Place text on the system clipboard so the user can "
                        "paste it elsewhere.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Write clipboard"))
        .setGroup("Clipboard")
        .setStatusText("Writing clipboard…")
        .addParameter("text", "string", "The text to place on the clipboard.", true);

    client->registerTool(tool, [](const QJsonObject& args) -> QJsonObject {
        QClipboard* clipboard = QApplication::clipboard();
        if (!clipboard)
            return toolError("no clipboard available");
        clipboard->setText(args["text"].toString());
        return toolOk();
    });
}

// --------------------------------------------------------------- System info

void registerCurrentDateTime(Client* client)
{
    Tool tool;
    tool.setName("current_datetime")
        .setDescription(
            "Get the user's current local date and time, UTC time and timezone. "
            "Use this instead of guessing — you have no internal clock.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Current date/time"))
        .setGroup("System");

    client->registerTool(tool, [](const QJsonObject&) -> QJsonObject {
        const QDateTime now = QDateTime::currentDateTime();
        return toolOk({{"local", now.toString(Qt::ISODate)},
                       {"utc", now.toUTC().toString(Qt::ISODate)},
                       {"timezone", QString::fromUtf8(QTimeZone::systemTimeZoneId())},
                       {"weekday", QLocale::c().dayName(now.date().dayOfWeek())}});
    });
}

void registerWait(Client* client)
{
    const double maxSeconds = 300.0;
    Tool tool;
    tool.setName("wait")
        .setDescription(
            "Pause for a number of seconds, then continue. Use it when you are asked to wait, "
            "or to give the application time after starting something that takes a moment, "
            "before you look at the result. Returns when the time is over.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Wait"))
        .setGroup("System")
        .setStatusText("Waiting…")
        .setReadOnly(true)
        .setTimeoutMs(int(maxSeconds * 1000) + 10000)
        .addParameter("seconds", "number", "How long to wait, 0.1 to 300.", true);

    client->registerAsyncTool(tool, [maxSeconds](const QJsonObject& input, ToolCompletion done) {
        // toVariant(): "30" from a model that sends numbers as text still counts.
        const double seconds = qBound(0.1, input.value("seconds").toVariant().toDouble(), maxSeconds);
        QTimer::singleShot(int(seconds * 1000), qApp, [done, seconds]() {
            done.finish(toolOk({{"waited_seconds", seconds}}));
        });
    });
}

void registerSystemInfo(Client* client)
{
    Tool tool;
    tool.setName("system_info")
        .setDescription(
            "Get information about the user's environment: operating system, "
            "Qt version, UI language/locale, application name and screen size.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "System info"))
        .setGroup("System");

    client->registerTool(tool, [](const QJsonObject&) -> QJsonObject {
        QJsonObject info{{"os", QSysInfo::prettyProductName()},
                         {"architecture", QSysInfo::currentCpuArchitecture()},
                         {"qtVersion", QString::fromLatin1(qVersion())},
                         {"locale", QLocale::system().name()}};
        if (qApp) {
            info["applicationName"]    = QApplication::applicationName();
            info["applicationVersion"] = QApplication::applicationVersion();
            if (QScreen* screen = QApplication::primaryScreen()) {
                info["screenWidth"]  = screen->geometry().width();
                info["screenHeight"] = screen->geometry().height();
            }
        }
        return toolOk(info);
    });
}

void registerOpenUrl(Client* client)
{
    Tool tool;
    tool.setName("open_url")
        .setDescription(
            "Open a URL in the user's default browser (or default handler for "
            "the scheme). Use for documentation links or web pages the user "
            "should see.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Open URL"))
        .setGroup("System")
        .setStatusText("Opening URL…")
        .addParameter("url", "string",
                      "Absolute URL including scheme, e.g. \"https://…\".", true);

    client->registerTool(tool, [](const QJsonObject& args) -> QJsonObject {
        const QUrl url(args["url"].toString());
        if (!url.isValid() || url.scheme().isEmpty())
            return toolError("invalid url");
        if (!QDesktopServices::openUrl(url))
            return toolError("failed to open url");
        return toolOk();
    });
}

// ---------------------------------------------------------------- Filesystem

enum class FsAccess { Read, Write };

// "Allow for the rest of this session" flags — per access kind, process-wide.
bool s_sessionAllowRead  = false;
bool s_sessionAllowWrite = false;

// A filesystem call waiting for the user's consent.
struct ConsentRequest
{
    QPointer<QWidget>            parent;
    QString                      description;
    ToolCompletion               done;
    std::function<QJsonObject()> work;
};

// Per access kind (index FsAccess): one consent box at a time, the other
// calls wait behind it - "allow for the session" in the open box then
// answers them too, as the old blocking dialogs did one after another.
QList<ConsentRequest> s_consentQueue[2];
bool                  s_consentBoxOpen[2] = {false, false};

bool& sessionAllowed(FsAccess access)
{
    return access == FsAccess::Write ? s_sessionAllowWrite : s_sessionAllowRead;
}

void showNextConsent(FsAccess access);

// After a box closed: the next one opens from the event loop, not at once. A
// cancelled turn or ~Client drops the queued calls right after the open one;
// by then they are skipped instead of flashing a box each. Until then the
// kind counts as busy, so new calls queue.
void showNextConsentLater(FsAccess access)
{
    QTimer::singleShot(0, qApp, [access]() {
        s_consentBoxOpen[int(access)] = false;
        showNextConsent(access);
    });
}

// Opens the consent box for the next queued call that still waits, running
// the ones the session already allows.
void showNextConsent(FsAccess access)
{
    QList<ConsentRequest>& queue = s_consentQueue[int(access)];
    while (!queue.isEmpty()) {
        const ConsentRequest request = queue.takeFirst();
        if (request.done.isFinished())
            continue;   // dropped while waiting (cancel, timeout)
        if (sessionAllowed(access)) {
            request.done.finish(request.work());
            continue;
        }

        s_consentBoxOpen[int(access)] = true;
        const QJsonObject declined = toolError("user declined", {{"reason", "consent_denied"}});
        QMessageBox* box = new QMessageBox(request.parent);
        box->setIcon(QMessageBox::Question);
        box->setWindowTitle(QCoreApplication::translate("QtLLM::BuiltinTools", "Allow filesystem access?"));
        box->setText(QCoreApplication::translate("QtLLM::BuiltinTools", "The assistant requests filesystem access:"));
        box->setInformativeText(request.description);
        QCheckBox* remember = new QCheckBox(
            access == FsAccess::Write
                ? QCoreApplication::translate("QtLLM::BuiltinTools", "Allow file writes for the rest of this session")
                : QCoreApplication::translate("QtLLM::BuiltinTools", "Allow file reads for the rest of this session"),
            box);
        box->setCheckBox(remember);
        box->setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        box->setDefaultButton(QMessageBox::No);

        const std::shared_ptr<bool> answered = std::make_shared<bool>(false);
        QObject::connect(box, &QDialog::finished, box,
                         [box, remember, access, request, declined, answered](int) {
            *answered = true;
            // The call was dropped meanwhile (cancel, timeout): no file access then.
            if (!request.done.isFinished()) {
                if (box->standardButton(box->clickedButton()) != QMessageBox::Yes) {
                    request.done.finish(declined);
                } else {
                    if (remember->isChecked())
                        sessionAllowed(access) = true;
                    request.done.finish(request.work());
                }
            }
            showNextConsentLater(access);
        });
        // Destroyed without finished(): its parent was deleted.
        QObject::connect(box, &QObject::destroyed, [access, answered]() {
            if (!*answered)
                showNextConsentLater(access);
        });
        openForTool(box, request.done, declined);
        return;
    }
}

// Consent dialog shown before every filesystem tool call (unless confirm is
// off or the user already allowed this access kind for the session). Runs
// `work` and reports its result once allowed; declining reports
// consent_denied. Runs on the GUI thread, without a nested event loop.
void runWithFilesystemConsent(QWidget* parent, bool confirm,
                              FsAccess access, const QString& description,
                              const ToolCompletion& done,
                              const std::function<QJsonObject()>& work)
{
    if (!confirm || sessionAllowed(access)) {
        done.finish(work());
        return;
    }
    s_consentQueue[int(access)].append(ConsentRequest{parent, description, done, work});
    if (!s_consentBoxOpen[int(access)])
        showNextConsent(access);
}

// Registers a filesystem tool whose `work` runs once the user consented;
// `describe` is what the consent dialog shows.
void registerFilesystemTool(Client* client, Tool tool, QWidget* dialogParent, bool confirm,
                            FsAccess access,
                            const std::function<QString(const QJsonObject&)>& describe,
                            const std::function<QJsonObject(const QJsonObject&)>& work)
{
    if (confirm)
        tool.setTimeoutMs(kUserWaitTimeoutMs);
    QPointer<QWidget> parent(dialogParent);
    client->registerAsyncTool(tool, [=](const QJsonObject& args, ToolCompletion done) {
        runWithFilesystemConsent(parent, confirm, access, describe(args), done,
                                 [work, args]() { return work(args); });
    });
}

QJsonObject listDirectoryWork(const QJsonObject& args)
{
    QDir dir(args["path"].toString());
    if (!dir.exists())
        return toolError("directory does not exist",
                         {{"path", args["path"].toString()}});

    QStringList nameFilters;
    const QString filter = args.value("nameFilter").toString();
    if (!filter.isEmpty())
        nameFilters << filter;

    const QFileInfoList infos = dir.entryInfoList(
        nameFilters, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
        QDir::DirsFirst | QDir::Name);

    const int offset = qMax(0, args.value("offset").toInt(0));
    const int limit  = qBound(1, args.value("limit").toInt(200), 500);
    QJsonArray entries;
    for (int i = offset; i < infos.size() && entries.size() < limit; ++i) {
        const QFileInfo& info = infos[i];
        entries.append(QJsonObject{
            {"name", info.fileName()},
            {"type", info.isDir() ? "dir" : "file"},
            {"size", static_cast<double>(info.size())}});
    }
    const int next = offset + entries.size();
    QJsonObject payload{{"entries", entries},
                        {"total", infos.size()},
                        {"truncated", next < infos.size()}};
    if (next < infos.size())
        payload["nextOffset"] = next;
    return toolOk(payload);
}

} // namespace

namespace Internal
{

QJsonObject readTextFileWork(const QJsonObject& args)
{
    const QString path = args["path"].toString();
    QFile file(path);
    if (!file.exists())
        return toolError("file does not exist", {{"path", path}});
    if (!file.open(QIODevice::ReadOnly))
        return toolError(QString("cannot open file: %1").arg(file.errorString()),
                         {{"path", path}});

    qint64 cap = args.value("maxBytes").toInt(16384);
    // All three arguments must share one type: Qt 6 adds mixed-type qBound
    // overloads, which make qBound<qint64>(int, qint64, int) ambiguous.
    cap = qBound(qint64(1), cap, qint64(262144));
    const qint64 offset = qBound(qint64(0), qint64(args.value("offset").toDouble(0)), file.size());

    file.seek(offset);
    // ponytail: a chunk boundary can split a multi-byte UTF-8 character
    // (one replacement character at the seam); align to character
    // boundaries if exact paging of non-ASCII text matters.
    const QByteArray data = file.read(cap);
    const qint64 next = offset + data.size();
    QJsonObject payload{{"content", QString::fromUtf8(data)},
                        {"size", static_cast<double>(file.size())},
                        {"truncated", next < file.size()}};
    if (next < file.size())
        payload["nextOffset"] = static_cast<double>(next);
    return toolOk(payload);
}

} // namespace Internal

namespace
{

void registerListDirectory(Client* client, QWidget* dialogParent, bool confirm)
{
    Tool tool;
    tool.setName("list_directory")
        .setDescription(
            "List the files and subfolders of a directory. Returns name, type "
            "('file'/'dir') and size in bytes per entry, 'limit' entries at a "
            "time (default 200). When 'truncated' is true, call again with "
            "'offset' set to the returned 'nextOffset' to get the rest.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "List directory"))
        .setGroup("Filesystem")
        .setStatusText("Listing directory…")
        .addParameter("path", "string", "Absolute directory path.", true)
        .addParameter("nameFilter", "string",
                      "Optional wildcard filter for file names, e.g. \"*.txt\".",
                      false)
        .addParameter("offset", "integer", "Index of the first entry to return (default 0).", false)
        .addParameter("limit", "integer", "Maximum number of entries (default 200, at most 500).", false)
        .setReadOnly(true);

    registerFilesystemTool(client, tool, dialogParent, confirm, FsAccess::Read,
        [](const QJsonObject& args) {
            return QCoreApplication::translate("QtLLM::BuiltinTools", "List directory:\n%1").arg(args["path"].toString());
        },
        listDirectoryWork);
}

void registerReadTextFile(Client* client, QWidget* dialogParent, bool confirm)
{
    Tool tool;
    tool.setName("read_text_file")
        .setDescription(
            "Read a text file (UTF-8) and return its content, maxBytes at a time "
            "(default 16384, maximum 262144). When 'truncated' is true, call "
            "again with 'offset' set to the returned 'nextOffset' to read on. "
            "Read only as much as the task needs - everything read stays in "
            "the conversation.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Read text file"))
        .setGroup("Filesystem")
        .setStatusText("Reading file…")
        .addParameter("path", "string", "Absolute file path.", true)
        .addParameter("maxBytes", "integer",
                      "Maximum number of bytes to return.", false)
        .addParameter("offset", "integer",
                      "Byte position to start reading at (default 0).", false)
        // The tool has its own, explicit size limit; the generic result cap
        // would cut a read the model deliberately asked for.
        .setMaxResultChars(0)
        .setReadOnly(true);

    registerFilesystemTool(client, tool, dialogParent, confirm, FsAccess::Read,
        [](const QJsonObject& args) {
            return QCoreApplication::translate("QtLLM::BuiltinTools", "Read file:\n%1").arg(args["path"].toString());
        },
        readTextFileWork);
}

// ---------------------------------------------------------- FileAttachments

const char* const kAttachedPathsProperty = "qtllm_attachedPaths";

} // namespace

namespace Internal
{

bool isAttachedPath(const Client* client, const QString& path)
{
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QStringList granted = client->property(kAttachedPathsProperty).toStringList();
    for (const QString& grant : granted) {
        if (path.compare(grant, cs) == 0)
            return true;
        // A root like "C:/" already ends in the separator.
        const QString prefix = grant.endsWith(QLatin1Char('/')) ? grant : grant + QLatin1Char('/');
        if (path.startsWith(prefix, cs))
            return true;
    }
    return false;
}

QString outputFileName(const QString& requested, const QString& fallback)
{
    // Only the name: "../../evil.txt" must not leave the output folder.
    const QString name = QFileInfo(requested).fileName();
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        return fallback;
    return name;
}

QJsonObject decodeFileContent(const QString& content, const QString& encoding, QByteArray& data)
{
    if (encoding == QLatin1String("text")) {
        data = content.toUtf8();
    } else if (encoding == QLatin1String("base64")) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        const QByteArray::FromBase64Result decoded = QByteArray::fromBase64Encoding(
            content.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded)
            return toolError("content is not valid base64");
        data = decoded.decoded;
#else
        data = QByteArray::fromBase64(content.toLatin1());
        if (data.isEmpty() && !content.isEmpty())
            return toolError("content is not valid base64");
#endif
    } else {
        return toolError("invalid value for 'encoding'",
                         {{"allowed_values", QJsonArray{"text", "base64"}}});
    }
    return QJsonObject();
}

QJsonObject writeOutputFile(Client* client, ChatDockWidget* chat, const QString& name, const QByteArray& data)
{
    // Removed at exit; one numbered folder per file, so names never collide.
    static QTemporaryDir outputDir;
    static int fileCount = 0;
    const QString folder = QString::number(++fileCount);
    if (!outputDir.isValid() || !QDir(outputDir.path()).mkpath(folder))
        return toolError("cannot create the output folder");
    const QString path = outputDir.path() + QLatin1Char('/') + folder + QLatin1Char('/') + name;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        return toolError(QString("cannot write file: %1").arg(file.errorString()),
                         {{"name", name}});
    file.close();

    BuiltinTools::allowAttachedPath(client, path);
    if (chat)
        chat->addOutputFile(path);
    return toolOk({{"path", path}, {"size", static_cast<double>(data.size())}});
}

} // namespace Internal

namespace
{

void registerFileAttachments(Client* client)
{
    Tool tool;
    tool.setName("read_attachment")
        .setDescription(
            "Read a file or list a folder the user attached to a message (the "
            "<attachment kind=... path=.../> tags in their messages). Works only "
            "on attached paths and on anything inside an attached folder. "
            "Folders: returns name, type ('file'/'dir') and size per entry, "
            "'limit' entries at a time (default 200); when 'truncated' is true, "
            "call again with 'offset' set to 'nextOffset'. Pictures (png, jpg, "
            "...) are returned as an image you can see. Other files (UTF-8 text): "
            "returns maxBytes at a time (default 16384, maximum 262144); when "
            "'truncated' is true, call again with 'offset' set to 'nextOffset'. "
#if QTLLM_HAS_PDF_READ
            "For PDFs use read_pdf. "
#endif
            "Read only as much as the task needs - everything read stays in "
            "the conversation.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Read attachment"))
        .setGroup("Attachments")
        .setStatusText("Reading attachment…")
        .addParameter("path", "string",
                      "Absolute path of an attached file or folder, or of an entry inside an attached folder.", true)
        .addParameter("nameFilter", "string",
                      "Folders only: wildcard filter for entry names, e.g. \"*.txt\".", false)
        .addParameter("offset", "integer",
                      "Folders: index of the first entry (default 0). Files: byte position to start reading at (default 0).", false)
        .addParameter("limit", "integer",
                      "Folders only: maximum number of entries (default 200, at most 500).", false)
        .addParameter("maxBytes", "integer",
                      "Files only: maximum number of bytes to return.", false)
        .setMaxResultChars(0)
        .setReadOnly(true);

    QPointer<Client> guard(client);
    client->registerTool(tool, [guard](const QJsonObject& args) -> QJsonObject {
        const QFileInfo info(args["path"].toString());
        const QString path = info.canonicalFilePath();
        if (path.isEmpty() || !guard || !isAttachedPath(guard, path))
            return toolError("path is not an attachment", {{"path", args["path"].toString()}});
        QJsonObject resolved = args;
        resolved["path"] = path;
        if (info.isDir())
            return listDirectoryWork(resolved);
        QFile file(path);
        const QByteArray head = file.open(QIODevice::ReadOnly) ? file.read(1024) : QByteArray();
        // Before the picture check: Qt Pdf's image plugin loads a PDF as a
        // picture of its first page.
        if (head.startsWith("%PDF")) {
#if QTLLM_HAS_PDF_READ
            return readPdfWork(path, resolved);
#else
            return toolOk({{"path", path}, {"size", static_cast<double>(info.size())}, {"binary", true},
                           {"note", "PDF file: text extraction is not available in this build "
                                    "(QtLLM without the Qt Pdf module). Ask the user to paste the text "
                                    "or attach screenshots of the pages."}});
#endif
        }
        // Pictures go to the model as images (protocol layer), not as bytes.
        const QImage image(path);
        if (!image.isNull())
            return toolImage(image, {{"path", path},
                                     {"width", image.width()},
                                     {"height", image.height()}});
        // Other binary content would reach the model as scrambled text.
        if (head.contains('\0'))
            return toolOk({{"path", path}, {"size", static_cast<double>(info.size())}, {"binary", true},
                           {"note", "binary file: its content cannot be shown as text"}});
        return readTextFileWork(resolved);
    });
}

// --------------------------------------------------------------- FileOutput

void registerFileOutput(Client* client, ChatDockWidget* chat)
{
    Tool tool;
    tool.setName("create_output_file")
        .setDescription(
            "Create a file for the user. It appears in the chat with a preview "
            "and a Save button; the user decides where to store it. Use it for "
            "text, code, CSV, SVG, or images as base64. Prefer SVG for drawings.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Create output file"))
        .setGroup("Output files")
        .setStatusText("Creating file…")
        .addParameter("name", "string",
                      "File name only, e.g. \"notes.txt\" or \"diagram.svg\".", true)
        .addParameter("content", "string",
                      "The file content: text, or base64 when encoding is 'base64'.", true)
        .addEnumParameter("encoding", {"text", "base64"},
                          "'text' (UTF-8, default) or 'base64' for binary files such as PNG.", false);

    QPointer<Client> clientGuard(client);
    QPointer<ChatDockWidget> chatGuard(chat);
    client->registerTool(tool, [clientGuard, chatGuard](const QJsonObject& args) -> QJsonObject {
        if (!chatGuard)
            return toolError("chat widget no longer available");

        QByteArray data;
        const QJsonObject error = decodeFileContent(args["content"].toString(),
            args.value("encoding").toString(QStringLiteral("text")), data);
        if (!error.isEmpty())
            return error;
        return writeOutputFile(clientGuard, chatGuard,
                               outputFileName(args["name"].toString(), QStringLiteral("output.txt")), data);
    });
}

void registerWriteTextFile(Client* client, QWidget* dialogParent, bool confirm)
{
    Tool tool;
    tool.setName("write_text_file")
        .setDescription(
            "Write text (UTF-8) to a file, creating it if needed. Set append to "
            "true to add to the end instead of overwriting. Parent directories "
            "must exist.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Write text file"))
        .setGroup("Filesystem")
        .setStatusText("Writing file…")
        .addParameter("path", "string", "Absolute file path.", true)
        .addParameter("content", "string", "The text to write.", true)
        .addParameter("append", "boolean",
                      "true appends, false (default) overwrites.", false);

    registerFilesystemTool(client, tool, dialogParent, confirm, FsAccess::Write,
        [](const QJsonObject& args) {
            return QCoreApplication::translate("QtLLM::BuiltinTools", "%1 file:\n%2")
                .arg(args.value("append").toBool(false) ? QCoreApplication::translate("QtLLM::BuiltinTools", "Append to")
                                                        : QCoreApplication::translate("QtLLM::BuiltinTools", "Write"))
                .arg(args["path"].toString());
        },
        [](const QJsonObject& args) -> QJsonObject {
        const QString path = args["path"].toString();
        QIODevice::OpenMode mode = QIODevice::WriteOnly | QIODevice::Text;
        if (args.value("append").toBool(false))
            mode |= QIODevice::Append;
        else
            mode |= QIODevice::Truncate;

        QFile file(path);
        if (!file.open(mode))
            return toolError(QString("cannot open file: %1").arg(file.errorString()),
                             {{"path", path}});

        const qint64 written = file.write(args["content"].toString().toUtf8());
        if (written < 0)
            return toolError(QString("write failed: %1").arg(file.errorString()),
                             {{"path", path}});
        return toolOk({{"bytesWritten", static_cast<double>(written)}});
    });
}

// ------------------------------------------------------------ RepeatingTask

// Owns the timers of the repeating-task tools. Child of the Client, so its
// lifetime matches the registered handlers. Output goes to the bound
// ChatDockWidget only — no API request, no token cost.
class RepeatingTaskManager : public QObject
{
public:
    RepeatingTaskManager(Client* client, ChatDockWidget* chat)
        : QObject(client)
        , m_client(client)
        , m_chat(chat)
    {}

    QJsonObject start(const QJsonObject& args)
    {
        if (!m_chat)
            return toolError("chat widget no longer available");

        QString id = args.value("id").toString();
        if (id.isEmpty())
            id = QString("task-%1").arg(++m_autoId);
        if (m_tasks.contains(id))
            return toolError("a task with this id already exists", {{"id", id}});

        Task task;
        task.intervalMs = qMax(100, args["intervalMs"].toInt());
        task.count      = qMax(0, args.value("count").toInt(0));
        task.message    = args["message"].toString();
        task.target     = args.value("target").toString(QStringLiteral("status"));
        task.notifyWhenDone = args.value("notifyWhenDone").toBool(false);
        task.iteration  = 0;
        if (task.message.isEmpty())
            return toolError("missing required parameter: message");

        task.timer = new QTimer(this);
        task.timer->setInterval(task.intervalMs);
        connect(task.timer, &QTimer::timeout, this, [this, id]() { tick(id); });
        m_tasks.insert(id, task);
        task.timer->start();

        return toolOk({{"id", id},
                       {"intervalMs", task.intervalMs},
                       {"count", task.count}});
    }

    QJsonObject cancel(const QString& id)
    {
        auto it = m_tasks.find(id);
        if (it == m_tasks.end())
            return toolError("no such task", {{"id", id}});
        const int done = it->iteration;
        remove(it);
        return toolOk({{"id", id}, {"iterationsDone", done}});
    }

    QJsonObject list() const
    {
        QJsonArray tasks;
        for (auto it = m_tasks.constBegin(); it != m_tasks.constEnd(); ++it)
            tasks.append(QJsonObject{{"id", it.key()},
                                     {"intervalMs", it->intervalMs},
                                     {"count", it->count},
                                     {"iteration", it->iteration},
                                     {"target", it->target}});
        return toolOk({{"tasks", tasks}});
    }

private:
    struct Task {
        QTimer* timer = nullptr;
        QString message;
        QString target;          // "status" | "chat"
        int     intervalMs = 0;
        int     count = 0;       // 0 = until canceled
        int     iteration = 0;
        bool    notifyWhenDone = false;
    };

    void tick(const QString& id)
    {
        auto it = m_tasks.find(id);
        if (it == m_tasks.end())
            return;
        if (!m_chat) {           // chat gone -> stop everything silently
            remove(it);
            return;
        }

        Task& task = *it;
        ++task.iteration;

        QString text = task.message;
        text.replace(QStringLiteral("{i}"), QString::number(task.iteration));
        text.replace(QStringLiteral("{count}"), QString::number(task.count));
        text.replace(QStringLiteral("{id}"), id);

        if (task.target == QLatin1String("chat"))
            m_chat->addAssistantMessage(text);
        else
            m_chat->setStatusText(text);

        if (task.count > 0 && task.iteration >= task.count) {
            const bool notify = task.notifyWhenDone;
            const int  done   = task.iteration;
            remove(it);
            // Optional new model turn — the only path that costs tokens.
            if (notify && m_client)
                m_client->sendToolMessage(
                    QStringLiteral("start_repeating_task"),
                    QJsonObject{{"id", id},
                                {"status", "finished"},
                                {"iterationsDone", done}});
        }
    }

    void remove(QMap<QString, Task>::iterator it)
    {
        it->timer->stop();
        it->timer->deleteLater();
        m_tasks.erase(it);
    }

    QPointer<Client>         m_client;
    QPointer<ChatDockWidget> m_chat;
    QMap<QString, Task>      m_tasks;
    int                      m_autoId = 0;
};

void registerRepeatingTask(Client* client, ChatDockWidget* chat)
{
    auto* manager = new RepeatingTaskManager(client, chat);

    Tool startTool;
    startTool.setName("start_repeating_task")
        .setDescription(
            "Start a repeating task that periodically writes a message into the "
            "chat window — purely local UI output, it costs no tokens and does "
            "not call you. The message may contain the placeholders {i} "
            "(iteration number, starts at 1), {count} and {id}, e.g. "
            "\"Counter: {i}/{count}\". Runs 'count' times, or until "
            "cancel_repeating_task if count is 0. target 'status' overwrites "
            "the status line each tick (good for counters); target 'chat' "
            "appends a chat message each tick (avoid for fast intervals). Set "
            "notifyWhenDone to true only if you need to be called back when "
            "the task finishes — that starts a new model turn and costs tokens.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Start repeating task"))
        .setGroup("Automation")
        .addParameter("intervalMs", "integer",
                      "Interval between ticks in milliseconds (minimum 100).", true)
        .addParameter("message", "string",
                      "Text shown each tick; supports {i}, {count}, {id}.", true)
        .addParameter("count", "integer",
                      "Number of ticks; 0 (default) repeats until canceled.", false)
        .addEnumParameter("target", {"status", "chat"},
                          "Where the message goes; default 'status'.", false)
        .addParameter("id", "string",
                      "Task id for cancelling; auto-generated when omitted.", false)
        .addParameter("notifyWhenDone", "boolean",
                      "true sends you a tool message when the task finished "
                      "(costs tokens). Default false.", false);
    client->registerTool(startTool, [manager](const QJsonObject& args) {
        return manager->start(args);
    });

    Tool cancelTool;
    cancelTool.setName("cancel_repeating_task")
        .setDescription("Cancel a repeating task started with "
                        "start_repeating_task.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Cancel repeating task"))
        .setGroup("Automation")
        .addParameter("id", "string", "Id of the task to cancel.", true);
    client->registerTool(cancelTool, [manager](const QJsonObject& args) {
        return manager->cancel(args["id"].toString());
    });

    Tool listTool;
    listTool.setName("list_repeating_tasks")
        .setDescription("List all currently running repeating tasks with their "
                        "id, interval and progress.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "List repeating tasks"))
        .setGroup("Automation");
    client->registerTool(listTool, [manager](const QJsonObject&) {
        return manager->list();
    });
}

} // namespace

// ------------------------------------------------------------- BuiltinTools

void BuiltinTools::registerTool(Client* client, BuiltinTool tool,
                                const Context& context)
{
    if (!client)
        return;
    if (!isAvailable(tool)) {
        qWarning("QtLLM::BuiltinTools: %s is not available in this build", qPrintable(toolName(tool)));
        return;
    }

    switch (tool) {
    case BuiltinTool::AskUserQuestion:
        InterviewTool::registerOn(client, context.chat);
        break;
    case BuiltinTool::FileDialog:
        registerFileDialog(client, context.dialogParent);
        break;
    case BuiltinTool::MessageBox:
        registerMessageBox(client, context.dialogParent);
        break;
    case BuiltinTool::ColorPicker:
        registerColorPicker(client, context.dialogParent);
        break;
    case BuiltinTool::ClipboardRead:
        registerClipboardRead(client);
        break;
    case BuiltinTool::ClipboardWrite:
        registerClipboardWrite(client);
        break;
    case BuiltinTool::CurrentDateTime:
        registerCurrentDateTime(client);
        break;
    case BuiltinTool::SystemInfo:
        registerSystemInfo(client);
        break;
    case BuiltinTool::OpenUrl:
        registerOpenUrl(client);
        break;
    case BuiltinTool::Wait:
        registerWait(client);
        break;
    case BuiltinTool::ListDirectory:
        registerListDirectory(client, context.dialogParent,
                              context.confirmFilesystemAccess);
        break;
    case BuiltinTool::ReadTextFile:
        registerReadTextFile(client, context.dialogParent,
                             context.confirmFilesystemAccess);
        break;
    case BuiltinTool::WriteTextFile:
        registerWriteTextFile(client, context.dialogParent,
                              context.confirmFilesystemAccess);
        break;
    case BuiltinTool::RepeatingTask:
        registerRepeatingTask(client, context.chat);
        break;
    case BuiltinTool::FileAttachments:
        registerFileAttachments(client);
        break;
    case BuiltinTool::FileOutput:
        registerFileOutput(client, context.chat);
        break;
#if QTLLM_HAS_FILE_TOOLBOX
    case BuiltinTool::ImageConvert:
        registerImageConvert(client, context.chat);
        break;
    case BuiltinTool::CreatePdf:
        registerCreatePdf(client, context.chat);
        break;
    case BuiltinTool::Zip:
        registerZip(client, context.chat);
        break;
#else
    case BuiltinTool::ImageConvert:
    case BuiltinTool::CreatePdf:
    case BuiltinTool::Zip:
#endif
    case BuiltinTool::ReadPdf:
#if QTLLM_HAS_PDF_READ
        registerReadPdf(client);
#endif
        break;
    }
}

void BuiltinTools::registerTools(Client* client, const QList<BuiltinTool>& tools,
                                 const Context& context)
{
    for (BuiltinTool tool : tools)
        registerTool(client, tool, context);
}

QString BuiltinTools::toolName(BuiltinTool tool)
{
    switch (tool) {
    case BuiltinTool::AskUserQuestion: return QStringLiteral("ask_user_question");
    case BuiltinTool::FileDialog:      return QStringLiteral("file_dialog");
    case BuiltinTool::MessageBox:      return QStringLiteral("show_message");
    case BuiltinTool::ColorPicker:     return QStringLiteral("pick_color");
    case BuiltinTool::ClipboardRead:   return QStringLiteral("clipboard_read");
    case BuiltinTool::ClipboardWrite:  return QStringLiteral("clipboard_write");
    case BuiltinTool::CurrentDateTime: return QStringLiteral("current_datetime");
    case BuiltinTool::SystemInfo:      return QStringLiteral("system_info");
    case BuiltinTool::OpenUrl:         return QStringLiteral("open_url");
    case BuiltinTool::Wait:            return QStringLiteral("wait");
    case BuiltinTool::ListDirectory:   return QStringLiteral("list_directory");
    case BuiltinTool::ReadTextFile:    return QStringLiteral("read_text_file");
    case BuiltinTool::WriteTextFile:   return QStringLiteral("write_text_file");
    // Registers cancel_repeating_task and list_repeating_tasks as well.
    case BuiltinTool::RepeatingTask:   return QStringLiteral("start_repeating_task");
    case BuiltinTool::FileAttachments: return QStringLiteral("read_attachment");
    case BuiltinTool::FileOutput:      return QStringLiteral("create_output_file");
    case BuiltinTool::ImageConvert:    return QStringLiteral("convert_image");
    case BuiltinTool::CreatePdf:       return QStringLiteral("create_pdf");
    // Registers create_zip as well.
    case BuiltinTool::Zip:             return QStringLiteral("read_zip");
    case BuiltinTool::ReadPdf:         return QStringLiteral("read_pdf");
    }
    return QString();
}

QList<BuiltinTool> BuiltinTools::allTools()
{
    QList<BuiltinTool> all{BuiltinTool::AskUserQuestion,
            BuiltinTool::FileDialog,
            BuiltinTool::MessageBox,
            BuiltinTool::ColorPicker,
            BuiltinTool::ClipboardRead,
            BuiltinTool::ClipboardWrite,
            BuiltinTool::CurrentDateTime,
            BuiltinTool::SystemInfo,
            BuiltinTool::OpenUrl,
            BuiltinTool::Wait,
            BuiltinTool::ListDirectory,
            BuiltinTool::ReadTextFile,
            BuiltinTool::WriteTextFile,
            BuiltinTool::RepeatingTask,
            BuiltinTool::FileAttachments,
            BuiltinTool::FileOutput,
            BuiltinTool::ImageConvert,
            BuiltinTool::CreatePdf,
            BuiltinTool::Zip,
            BuiltinTool::ReadPdf};
    QList<BuiltinTool> available;
    for (BuiltinTool tool : all) {
        if (isAvailable(tool))
            available.append(tool);
    }
    return available;
}

bool BuiltinTools::isAvailable(BuiltinTool tool)
{
    switch (tool) {
    case BuiltinTool::ImageConvert:
    case BuiltinTool::CreatePdf:
    case BuiltinTool::Zip:
        return QTLLM_HAS_FILE_TOOLBOX != 0;
    case BuiltinTool::ReadPdf:
        return QTLLM_HAS_FILE_TOOLBOX != 0 && QTLLM_HAS_PDF_READ != 0;
    default:
        return true;
    }
}

void BuiltinTools::allowAttachedPath(Client* client, const QString& path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (!client || canonical.isEmpty())
        return;
    QStringList granted = client->property(kAttachedPathsProperty).toStringList();
    if (!granted.contains(canonical)) {
        granted.append(canonical);
        client->setProperty(kAttachedPathsProperty, granted);
    }
}

} // namespace QtLLM
