#pragma once
#include "QtLLM_base.h"
#include <QString>
#include <QList>

class QWidget;

namespace QtLLM
{

class Client;
class ChatDockWidget;

// Predefined tools the library offers out of the box. Each value can be
// registered individually — the host app decides exactly which capabilities
// the model gets. Nothing is registered automatically.
enum class BuiltinTool
{
    AskUserQuestion,  // interactive question form in the chat (InterviewTool)
    FileDialog,       // native open/save/folder dialog, filter + start path
    MessageBox,       // info/warning box or yes-no confirmation dialog
    ColorPicker,      // QColorDialog, returns the chosen color
    ClipboardRead,    // read text from the system clipboard
    ClipboardWrite,   // place text on the system clipboard
    CurrentDateTime,  // local + UTC time, timezone (models have no clock)
    SystemInfo,       // OS, Qt version, locale, app name, screen geometry
    OpenUrl,          // open a URL in the default browser/handler
    Wait,             // pause for N seconds, then continue (asynchronous: the
                      // application stays responsive, Cancel ends it)
    ListDirectory,    // list files/folders of a directory
    ReadTextFile,     // read a text file (size-capped)
    WriteTextFile,    // write/append a text file — gate with the consent hook
    RepeatingTask,    // registers 3 tools: start_repeating_task /
                      // cancel_repeating_task / list_repeating_tasks —
                      // periodic messages into the chat/status line, purely
                      // local (no tokens); needs Context::chat
    FileAttachments,  // registers read_attachment, which reads files and
                      // folders the user dropped into the ChatDockWidget;
                      // no consent dialog
    FileOutput,       // registers create_output_file: the model creates a file
                      // (temporary folder) that shows up in the chat with a
                      // preview and a Save button; needs Context::chat
    // File toolbox (build option QTLLM_TOOLBOX_FILES, see isAvailable()).
    // Inputs must be attached (allowAttachedPath), results are output files
    // in the chat; all need Context::chat except read_zip.
    ImageConvert,     // convert_image: format, resize, crop, rotate
    CreatePdf,        // create_pdf: Markdown or HTML to PDF
    Zip,              // registers read_zip and create_zip
    ReadPdf,          // read_pdf: text per page, optional page images; needs
                      // QtPdf at build time (QTLLM_HAS_PDF_READ); no chat needed
};

// Registrar for the built-in tools:
//
//   QtLLM::BuiltinTools::registerTools(&client,
//       { QtLLM::BuiltinTool::AskUserQuestion,
//         QtLLM::BuiltinTool::FileDialog,
//         QtLLM::BuiltinTool::CurrentDateTime },
//       { /*chat*/ chatDock, /*dialogParent*/ this });
//
// Every tool arrives with UI metadata (title/group/statusText) set, so it
// shows up nicely in settings dialogs and the ChatDockWidget status line.
// After registration they behave like any user tool: setToolEnabled,
// consent hook, validation and the call cap all apply.
class QT_LLM_API BuiltinTools
{
public:
    struct Context
    {
        // Required by AskUserQuestion (where the interview card is shown).
        ChatDockWidget* chat = nullptr;
        // Parent for the dialogs (FileDialog, MessageBox, ColorPicker,
        // filesystem consent). May stay nullptr — dialogs are then unparented.
        // The dialogs open window-modal to it without a nested event loop
        // (asynchronous tools); Client::cancelRequest() closes an open one.
        QWidget* dialogParent = nullptr;

        // When true (default), ListDirectory/ReadTextFile ask the user for
        // read consent and WriteTextFile for write consent before every call.
        // The consent dialog offers "Allow for the rest of this session";
        // that choice persists per access kind (read/write) for the process
        // lifetime. Declining returns {"status":"error","message":"user
        // declined"} to the model. Set false if the app gates filesystem
        // access itself (e.g. via Client::setToolConsentHandler).
        bool confirmFilesystemAccess = true;
    };

    // Register one built-in tool on the client. Registering a tool whose
    // context requirement is missing (e.g. AskUserQuestion without chat)
    // still works — the tool then returns an error result when called.
    static void registerTool(Client* client, BuiltinTool tool,
                             const Context& context = {});

    // Register several built-in tools at once (one schema sync per tool —
    // do this before the first sendPrompt to keep the prompt cache warm).
    static void registerTools(Client* client, const QList<BuiltinTool>& tools,
                              const Context& context = {});

    // Model-facing tool name for an enum value, e.g. "file_dialog".
    static QString toolName(BuiltinTool tool);

    // All available enum values, in declaration order. Basis for settings
    // UIs that offer every built-in tool as a checkbox.
    static QList<BuiltinTool> allTools();

    // False for tools this build of the library leaves out: the file toolbox
    // (QTLLM_TOOLBOX_FILES=OFF) and ReadPdf without QtPdf. allTools() skips
    // them and registerTool() registers nothing for them.
    static bool isAvailable(BuiltinTool tool);

    // Grants read_attachment access to `path` (a file, or a folder with
    // everything inside it). Missing paths are ignored. The ChatDockWidget
    // calls this for files the user attached; tags in message text never
    // grant anything.
    static void allowAttachedPath(Client* client, const QString& path);

private:
    BuiltinTools() = delete;
};

} // namespace QtLLM
