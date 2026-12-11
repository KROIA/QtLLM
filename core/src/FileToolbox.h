#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace QtLLM
{

class Client;
class ChatDockWidget;

// Internal glue between BuiltinTools.cpp and FileToolbox.cpp, not exported.
namespace Internal
{

// Defined in BuiltinTools.cpp.

// True when `canonicalPath` is a path granted with allowAttachedPath or lies inside one.
bool isAttachedPath(const Client* client, const QString& canonicalPath);

// read_text_file's work: args path (a file), offset, maxBytes.
QJsonObject readTextFileWork(const QJsonObject& args);

// Only the file name of `requested`; `fallback` when that is empty, "." or "..".
QString outputFileName(const QString& requested, const QString& fallback);

// Decodes `content` ("text" = UTF-8, "base64") into `data`. Returns an empty
// object on success, otherwise the toolError for the model.
QJsonObject decodeFileContent(const QString& content, const QString& encoding, QByteArray& data);

// Writes `data` as `name` into a fresh numbered folder of the process-wide
// output directory, grants it for read_attachment and shows it in the chat.
// Returns toolOk({path, size}) or a toolError.
QJsonObject writeOutputFile(Client* client, ChatDockWidget* chat, const QString& name, const QByteArray& data);

#if QTLLM_HAS_FILE_TOOLBOX
// Defined in FileToolbox.cpp.
void registerImageConvert(Client* client, ChatDockWidget* chat);
void registerCreatePdf(Client* client, ChatDockWidget* chat);
void registerZip(Client* client, ChatDockWidget* chat);
#if QTLLM_HAS_PDF_READ
void registerReadPdf(Client* client);
// read_pdf's work on an already granted, canonical path; read_attachment
// uses it for PDFs too.
QJsonObject readPdfWork(const QString& path, const QJsonObject& args);
#endif
#endif

} // namespace Internal

} // namespace QtLLM
