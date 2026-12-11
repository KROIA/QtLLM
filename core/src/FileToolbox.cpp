#include "BuiltinTools.h"

#if QTLLM_HAS_FILE_TOOLBOX

#include "FileToolbox.h"
#include "ChatDockWidget.h"
#include "Client.h"
#include "Tool.h"
#include "ToolResult.h"
#include "3rdparty/miniz/miniz.h"

#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPointer>
#include <QSet>
#include <QTextDocument>
#include <QAbstractTextDocumentLayout>
#include <QTransform>
#if QTLLM_HAS_PDF_READ
#include <QPdfDocument>
#include <QPdfSelection>
#endif

namespace QtLLM
{
namespace Internal
{

namespace
{

// A whole zip is read into memory, and so is one extracted entry.
const qint64 kMaxZipFileBytes  = 256 * 1024 * 1024;
const qint64 kMaxZipEntryBytes = 64 * 1024 * 1024;   // zip bomb guard

QJsonObject noChat()
{
    return toolError("chat widget no longer available");
}

// Canonical path of a granted input, or empty.
QString grantedInput(const QPointer<Client>& client, const QString& path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (canonical.isEmpty() || !client || !isAttachedPath(client, canonical))
        return QString();
    return canonical;
}

QJsonObject notAttached(const QString& path)
{
    return toolError("path is not an attachment", {{"path", path}});
}

QJsonArray formatList(const QList<QByteArray>& formats)
{
    QJsonArray list;
    for (const QByteArray& format : formats)
        list.append(QString::fromLatin1(format));
    return list;
}

// `name` with `extension` (".pdf") appended unless it already ends in it.
QString withExtension(const QString& name, const QString& extension)
{
    return name.endsWith(extension, Qt::CaseInsensitive) ? name : name + extension;
}

// A paged UTF-8 window of `data`, as read_text_file returns it.
QJsonObject textPage(const QByteArray& data, const QJsonObject& args, QJsonObject payload)
{
    const qint64 cap = qBound(qint64(1), qint64(args.value("maxBytes").toInt(16384)), qint64(262144));
    const qint64 offset = qBound(qint64(0), qint64(args.value("offset").toDouble(0)), qint64(data.size()));
    const QByteArray chunk = data.mid(int(offset), int(cap));
    const qint64 next = offset + chunk.size();
    payload["content"] = QString::fromUtf8(chunk);
    payload["size"] = static_cast<double>(data.size());
    payload["truncated"] = next < data.size();
    if (next < data.size())
        payload["nextOffset"] = static_cast<double>(next);
    return toolOk(payload);
}

// Zip entry name with forward slashes, no leading "/", no drive letter and
// no "." segments; empty when it is unusable (empty, or a ".." segment).
QString normalizeEntryName(QString name)
{
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (name.size() >= 2 && name[1] == QLatin1Char(':'))
        name = name.mid(2);
    QStringList parts;
    for (const QString& part : name.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        if (part == QLatin1String(".."))
            return QString();
        if (part != QLatin1String("."))
            parts.append(part);
    }
    return parts.join(QLatin1Char('/'));
}

} // namespace

// ------------------------------------------------------------- convert_image

void registerImageConvert(Client* client, ChatDockWidget* chat)
{
    QJsonObject cropSchema{
        {"type", "object"},
        {"description", "Region to keep, in pixels of the source image; applied before scaling, clamped to the image."},
        {"properties", QJsonObject{{"x", QJsonObject{{"type", "integer"}}},
                                   {"y", QJsonObject{{"type", "integer"}}},
                                   {"width", QJsonObject{{"type", "integer"}}},
                                   {"height", QJsonObject{{"type", "integer"}}}}},
        {"required", QJsonArray{"x", "y", "width", "height"}}};

    Tool tool;
    tool.setName("convert_image")
        .setDescription(
            "Convert an attached image (png, jpg, webp, bmp, gif, svg, ...) to another "
            "format, optionally cropped, resized and rotated. The result appears in the "
            "chat as an output file the user can save. Giving only width or only height "
            "keeps the aspect ratio; SVG is rendered at the target size, so it stays sharp.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Convert image"))
        .setGroup("Files")
        .setStatusText("Converting image…")
        .addParameter("path", "string", "Absolute path of an attached image.", true)
        .addParameter("format", "string", "Target format, e.g. \"png\", \"jpg\", \"webp\".", true)
        .addParameter("width", "integer", "Target width in pixels.", false)
        .addParameter("height", "integer", "Target height in pixels.", false)
        .addParameter("quality", "integer", "1-100, for jpg and webp.", false)
        .addParameter("rotate", "integer", "Clockwise rotation: 90, 180 or 270.", false)
        .addRawParameter("crop", cropSchema, false);

    QPointer<Client> clientGuard(client);
    QPointer<ChatDockWidget> chatGuard(chat);
    client->registerTool(tool, [clientGuard, chatGuard](const QJsonObject& args) -> QJsonObject {
        if (!chatGuard)
            return noChat();
        const QString path = grantedInput(clientGuard, args["path"].toString());
        if (path.isEmpty())
            return notAttached(args["path"].toString());

        const QString format = args["format"].toString().toLower();
        const QList<QByteArray> writeFormats = QImageWriter::supportedImageFormats();
        if (!writeFormats.contains(format.toLatin1()))
            return toolError("unsupported format", {{"supported_formats", formatList(writeFormats)}});

        const int rotate = args.value("rotate").toInt(0);
        if (rotate != 0 && rotate != 90 && rotate != 180 && rotate != 270)
            return toolError("rotate must be 90, 180 or 270");

        QImageReader reader(path);
        const QJsonObject unreadable = toolError("cannot read image",
            {{"supported_read_formats", formatList(QImageReader::supportedImageFormats())}});
        if (!reader.canRead())
            return unreadable;

        // Crop and scale through the reader where it knows the size: an SVG
        // is then rendered at the target size instead of scaled up blurry.
        const QSize full = reader.size();
        QRect crop;
        if (args.contains("crop")) {
            const QJsonObject c = args["crop"].toObject();
            crop = QRect(c["x"].toInt(), c["y"].toInt(), c["width"].toInt(), c["height"].toInt());
        }
        QImage image;
        if (full.isValid()) {
            if (crop.isValid()) {
                crop = crop.intersected(QRect(QPoint(0, 0), full));
                if (crop.isEmpty())
                    return toolError("crop lies outside the image");
                reader.setClipRect(crop);
            }
            const QSize base = crop.isValid() ? crop.size() : full;
            const int w = args.value("width").toInt(0);
            const int h = args.value("height").toInt(0);
            QSize target = base;
            if (w > 0 && h > 0)
                target = QSize(w, h);
            else if (w > 0)
                target = QSize(w, qMax(1, qRound(double(base.height()) * w / base.width())));
            else if (h > 0)
                target = QSize(qMax(1, qRound(double(base.width()) * h / base.height())), h);
            if (target != base)
                reader.setScaledSize(target);
            image = reader.read();
        } else {
            // ponytail: no size before decoding (rare formats): crop and
            // scale in memory, aspect ratio from width alone or height alone.
            image = reader.read();
            if (!image.isNull() && crop.isValid())
                image = image.copy(crop.intersected(image.rect()));
            const int w = args.value("width").toInt(0);
            const int h = args.value("height").toInt(0);
            if (!image.isNull() && (w > 0 || h > 0)) {
                if (w > 0 && h > 0)
                    image = image.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                else if (w > 0)
                    image = image.scaledToWidth(w, Qt::SmoothTransformation);
                else
                    image = image.scaledToHeight(h, Qt::SmoothTransformation);
            }
        }
        if (image.isNull())
            return unreadable;

        if (rotate != 0)
            image = image.transformed(QTransform().rotate(rotate));

        // Formats without alpha would turn transparent areas black.
        if (image.hasAlphaChannel() && (format == "jpg" || format == "jpeg" || format == "bmp")) {
            QImage flat(image.size(), QImage::Format_RGB32);
            flat.fill(Qt::white);
            QPainter painter(&flat);
            painter.drawImage(0, 0, image);
            painter.end();
            image = flat;
        }

        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, format.toLatin1());
        if (args.contains("quality"))
            writer.setQuality(qBound(1, args["quality"].toInt(), 100));
        if (!writer.write(image))
            return toolError("cannot write image", {{"error", writer.errorString()}});

        QJsonObject result = writeOutputFile(clientGuard, chatGuard,
            QFileInfo(path).completeBaseName() + QLatin1Char('.') + format, buffer.data());
        if (result["status"].toString() == QLatin1String("ok")) {
            result["width"] = image.width();
            result["height"] = image.height();
        }
        return result;
    });
}

// ---------------------------------------------------------------- create_pdf

void registerCreatePdf(Client* client, ChatDockWidget* chat)
{
    Tool tool;
    tool.setName("create_pdf")
        .setDescription(
            "Create a PDF document from Markdown (default) or HTML. The result appears "
            "in the chat as an output file the user can save.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Create PDF"))
        .setGroup("Files")
        .setStatusText("Creating PDF…")
        .addParameter("name", "string", "File name, e.g. \"report.pdf\" (\".pdf\" is added if missing).", true)
        .addParameter("content", "string", "The document text.", true)
        .addEnumParameter("format", {"markdown", "html"}, "Markup of content; default 'markdown'.", false)
        .addEnumParameter("pageSize", {"A4", "Letter"}, "Paper size; default 'A4'.", false);

    QPointer<Client> clientGuard(client);
    QPointer<ChatDockWidget> chatGuard(chat);
    client->registerTool(tool, [clientGuard, chatGuard](const QJsonObject& args) -> QJsonObject {
        if (!chatGuard)
            return noChat();
        const QString format = args.value("format").toString(QStringLiteral("markdown"));
        if (format != QLatin1String("markdown") && format != QLatin1String("html"))
            return toolError("invalid value for 'format'", {{"allowed_values", QJsonArray{"markdown", "html"}}});
        const QString pageSize = args.value("pageSize").toString(QStringLiteral("A4"));
        if (pageSize != QLatin1String("A4") && pageSize != QLatin1String("Letter"))
            return toolError("invalid value for 'pageSize'", {{"allowed_values", QJsonArray{"A4", "Letter"}}});
        const QString name = withExtension(outputFileName(args["name"].toString(), QStringLiteral("output.pdf")),
                                           QStringLiteral(".pdf"));

        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        int pages = 0;
        {
            QPdfWriter writer(&buffer);
            writer.setTitle(QFileInfo(name).completeBaseName());
            writer.setResolution(300);
            writer.setPageSize(QPageSize(pageSize == QLatin1String("A4") ? QPageSize::A4 : QPageSize::Letter));
            writer.setPageMargins(QMarginsF(20, 20, 20, 20), QPageLayout::Millimeter);

            QTextDocument doc;
            QFont font = doc.defaultFont();
            font.setPointSize(11);
            doc.setDefaultFont(font);
            // Laid out on the writer itself: point sizes come out true to size,
            // and pageCount() matches the printed pages.
            doc.documentLayout()->setPaintDevice(&writer);
            doc.setPageSize(QSizeF(writer.width(), writer.height()));
            if (format == QLatin1String("html"))
                doc.setHtml(args["content"].toString());
            else
                doc.setMarkdown(args["content"].toString());
            doc.print(&writer);
            pages = doc.pageCount();
        }

        QJsonObject result = writeOutputFile(clientGuard, chatGuard, name, buffer.data());
        if (result["status"].toString() == QLatin1String("ok"))
            result["pages"] = pages;
        return result;
    });
}

// ---------------------------------------------------------- read_zip / create_zip

namespace
{

// Closes a miniz reader or writer on every return path.
struct ZipArchive
{
    mz_zip_archive zip;
    bool writing = false;
    ZipArchive() { mz_zip_zero_struct(&zip); }
    ~ZipArchive()
    {
        if (writing)
            mz_zip_writer_end(&zip);
        else
            mz_zip_reader_end(&zip);
    }
};

QJsonObject readZip(const QPointer<Client>& client, const QJsonObject& args)
{
    const QString path = grantedInput(client, args["path"].toString());
    if (path.isEmpty())
        return notAttached(args["path"].toString());

    // Read into memory: miniz's file functions use fopen, which takes no
    // UTF-8 paths on Windows.
    QFile file(path);
    if (file.size() > kMaxZipFileBytes)
        return toolError("zip file too large", {{"size", static_cast<double>(file.size())}});
    if (!file.open(QIODevice::ReadOnly))
        return toolError(QString("cannot open file: %1").arg(file.errorString()), {{"path", path}});
    const QByteArray data = file.readAll();

    ZipArchive archive;
    if (!mz_zip_reader_init_mem(&archive.zip, data.constData(), size_t(data.size()), 0))
        return toolError("not a valid zip file", {{"path", path}});
    const int count = int(mz_zip_reader_get_num_files(&archive.zip));

    const QString entry = args.value("entry").toString();
    if (entry.isEmpty()) {
        const int offset = qMax(0, args.value("offset").toInt(0));
        const int limit  = qBound(1, args.value("limit").toInt(200), 500);
        QJsonArray entries;
        for (int i = offset; i < count && entries.size() < limit; ++i) {
            mz_zip_archive_file_stat stat;
            if (!mz_zip_reader_file_stat(&archive.zip, mz_uint(i), &stat))
                continue;
            entries.append(QJsonObject{
                {"name", QString::fromUtf8(stat.m_filename)},
                {"size", static_cast<double>(stat.m_uncomp_size)},
                {"compressedSize", static_cast<double>(stat.m_comp_size)},
                {"isDir", bool(stat.m_is_directory)}});
        }
        const int next = offset + entries.size();
        QJsonObject payload{{"entries", entries}, {"total", count}, {"truncated", next < count}};
        if (next < count)
            payload["nextOffset"] = next;
        return toolOk(payload);
    }

    const int index = mz_zip_reader_locate_file(&archive.zip, entry.toUtf8().constData(), nullptr,
                                                MZ_ZIP_FLAG_CASE_SENSITIVE);
    mz_zip_archive_file_stat stat;
    if (index < 0 || !mz_zip_reader_file_stat(&archive.zip, mz_uint(index), &stat))
        return toolError("no such entry", {{"entry", entry}});
    if (stat.m_is_directory)
        return toolError("entry is a folder", {{"entry", entry}});
    if (stat.m_uncomp_size > mz_uint64(kMaxZipEntryBytes))
        return toolError("entry too large", {{"entry", entry}, {"size", static_cast<double>(stat.m_uncomp_size)}});

    size_t size = 0;
    void* extracted = mz_zip_reader_extract_to_heap(&archive.zip, mz_uint(index), &size, 0);
    if (!extracted)
        return toolError("cannot extract entry", {{"entry", entry}});
    const QByteArray bytes(static_cast<const char*>(extracted), int(size));
    mz_free(extracted);

    QImage image;
    if (image.loadFromData(bytes))
        return toolImage(image, {{"entry", entry}, {"width", image.width()}, {"height", image.height()}});
    if (bytes.left(512).contains('\0'))
        return toolOk({{"entry", entry}, {"binary", true}, {"size", static_cast<double>(bytes.size())}});
    return textPage(bytes, args, QJsonObject{{"entry", entry}});
}

QJsonObject createZip(const QPointer<Client>& client, ChatDockWidget* chat, const QJsonObject& args)
{
    QList<QPair<QString, QByteArray>> entries;
    QSet<QString> names;
    auto add = [&](const QString& rawName, const QByteArray& data) -> QJsonObject {
        const QString name = normalizeEntryName(rawName);
        if (name.isEmpty())
            return toolError("invalid entry name", {{"name", rawName}});
        if (names.contains(name))
            return toolError("duplicate entry name", {{"name", name}});
        names.insert(name);
        entries.append(qMakePair(name, data));
        return QJsonObject();
    };
    auto readAll = [](const QString& path, QByteArray& data) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        data = file.readAll();
        return true;
    };

    // ponytail: everything is held in memory until the archive is written;
    // stream through mz_zip_writer_add_read_buf_callback if huge folders matter.
    for (const QJsonValue& value : args.value("paths").toArray()) {
        const QString path = grantedInput(client, value.toString());
        if (path.isEmpty())
            return notAttached(value.toString());
        const QFileInfo info(path);
        QByteArray data;
        if (info.isFile()) {
            if (!readAll(path, data))
                return toolError("cannot read file", {{"path", path}});
            const QJsonObject error = add(info.fileName(), data);
            if (!error.isEmpty())
                return error;
            continue;
        }
        const QString folderName = info.fileName().isEmpty() ? QStringLiteral("folder") : info.fileName();
        const QDir root(path);
        QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString filePath = it.next();
            // A link inside the folder may point outside the grant.
            const QString canonical = QFileInfo(filePath).canonicalFilePath();
            if (canonical.isEmpty() || !isAttachedPath(client, canonical))
                continue;
            if (!readAll(filePath, data))
                return toolError("cannot read file", {{"path", filePath}});
            const QJsonObject error = add(folderName + QLatin1Char('/') + root.relativeFilePath(filePath), data);
            if (!error.isEmpty())
                return error;
        }
    }
    for (const QJsonValue& value : args.value("files").toArray()) {
        const QJsonObject file = value.toObject();
        QByteArray data;
        QJsonObject error = decodeFileContent(file["content"].toString(),
                                              file.value("encoding").toString(QStringLiteral("text")), data);
        if (error.isEmpty())
            error = add(file["name"].toString(), data);
        if (!error.isEmpty())
            return error;
    }
    if (entries.isEmpty())
        return toolError("nothing to zip: give 'paths' or 'files'");

    ZipArchive archive;
    archive.writing = true;
    if (!mz_zip_writer_init_heap(&archive.zip, 0, 0))
        return toolError("cannot create the zip");
    for (const auto& entry : entries) {
        if (!mz_zip_writer_add_mem(&archive.zip, entry.first.toUtf8().constData(), entry.second.constData(),
                                   size_t(entry.second.size()), MZ_DEFAULT_COMPRESSION))
            return toolError("cannot add entry", {{"name", entry.first},
                                                  {"error", QString::fromLatin1(mz_zip_get_error_string(mz_zip_get_last_error(&archive.zip)))}});
    }
    void* buffer = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&archive.zip, &buffer, &size))
        return toolError("cannot create the zip");
    const QByteArray zipped(static_cast<const char*>(buffer), int(size));
    mz_free(buffer);

    const QString name = withExtension(outputFileName(args["name"].toString(), QStringLiteral("archive.zip")),
                                       QStringLiteral(".zip"));
    QJsonObject result = writeOutputFile(client, chat, name, zipped);
    if (result["status"].toString() == QLatin1String("ok"))
        result["entries"] = int(entries.size());
    return result;
}

} // namespace

void registerZip(Client* client, ChatDockWidget* chat)
{
    Tool readTool;
    readTool.setName("read_zip")
        .setDescription(
            "Look into an attached zip file. Without 'entry': lists the entries (name, "
            "size, compressedSize, isDir), 'limit' at a time (default 200, at most 500); "
            "when 'truncated' is true, call again with 'offset' set to 'nextOffset'. With "
            "'entry': reads that entry - a picture comes back as an image, text as UTF-8 "
            "maxBytes at a time (default 16384, maximum 262144, page with 'offset'), other "
            "binary data only as its size.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Read zip"))
        .setGroup("Files")
        .setStatusText("Reading zip…")
        .addParameter("path", "string", "Absolute path of an attached .zip file.", true)
        .addParameter("entry", "string", "Entry name as listed, e.g. \"docs/readme.txt\".", false)
        .addParameter("offset", "integer",
                      "Listing: index of the first entry. Entry: byte position to start reading at.", false)
        .addParameter("limit", "integer", "Listing only: maximum number of entries.", false)
        .addParameter("maxBytes", "integer", "Entry only: maximum number of bytes to return.", false)
        .setMaxResultChars(0)
        .setReadOnly(true);

    QPointer<Client> clientGuard(client);
    client->registerTool(readTool, [clientGuard](const QJsonObject& args) {
        return readZip(clientGuard, args);
    });

    QJsonObject fileSchema{
        {"type", "array"},
        {"description", "Files written from text: name (may contain folders, e.g. \"src/main.cpp\"), "
                        "content, encoding 'text' (default) or 'base64'."},
        {"items", QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{{"name", QJsonObject{{"type", "string"}}},
                                       {"content", QJsonObject{{"type", "string"}}},
                                       {"encoding", QJsonObject{{"type", "string"},
                                                                {"enum", QJsonArray{"text", "base64"}}}}}},
            {"required", QJsonArray{"name", "content"}}}}};
    QJsonObject pathsSchema{
        {"type", "array"},
        {"description", "Attached files and folders; a folder goes in with everything inside it, under its own name."},
        {"items", QJsonObject{{"type", "string"}}}};

    Tool createTool;
    createTool.setName("create_zip")
        .setDescription(
            "Pack attached files and folders and/or files given as text into a zip. The "
            "zip appears in the chat as an output file the user can save. Give at least "
            "one of 'paths' and 'files'.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Create zip"))
        .setGroup("Files")
        .setStatusText("Creating zip…")
        .addParameter("name", "string", "File name, e.g. \"project.zip\" (\".zip\" is added if missing).", true)
        .addRawParameter("paths", pathsSchema, false)
        .addRawParameter("files", fileSchema, false);

    QPointer<ChatDockWidget> chatGuard(chat);
    client->registerTool(createTool, [clientGuard, chatGuard](const QJsonObject& args) -> QJsonObject {
        if (!chatGuard)
            return noChat();
        return createZip(clientGuard, chatGuard, args);
    });
}

#if QTLLM_HAS_PDF_READ

// ------------------------------------------------------------------ read_pdf

void registerReadPdf(Client* client)
{
    Tool tool;
    tool.setName("read_pdf")
        .setDescription(
            "Extract the text of an attached PDF page by page, at most 20 pages per call "
            "(default: 10 from fromPage). When 'truncated' is true, call again with "
            "fromPage set to 'nextPage'. Set render to true for scanned PDFs or when the "
            "layout and figures matter: the pages (at most 5 per call) then also come back "
            "as images - images are expensive, so render only the pages you need.")
        .setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Read PDF"))
        .setGroup("Files")
        .setStatusText("Reading PDF…")
        .addParameter("path", "string", "Absolute path of an attached .pdf file.", true)
        .addParameter("fromPage", "integer", "First page, 1-based (default 1).", false)
        .addParameter("toPage", "integer", "Last page (default fromPage + 9).", false)
        .addParameter("render", "boolean", "true also returns the pages as images (default false).", false)
        .setMaxResultChars(0)
        .setReadOnly(true);

    QPointer<Client> clientGuard(client);
    client->registerTool(tool, [clientGuard](const QJsonObject& args) -> QJsonObject {
        const QString path = grantedInput(clientGuard, args["path"].toString());
        if (path.isEmpty())
            return notAttached(args["path"].toString());
        return readPdfWork(path, args);
    });
}

QJsonObject readPdfWork(const QString& path, const QJsonObject& args)
{
    {
        QPdfDocument doc;
        const QPdfDocument::Error error = doc.load(path);
        if (error != QPdfDocument::Error::None || doc.status() != QPdfDocument::Status::Ready) {
            QString reason = QStringLiteral("cannot read the PDF");
            if (error == QPdfDocument::Error::IncorrectPassword)
                reason = QStringLiteral("the PDF is password-protected");
            else if (error == QPdfDocument::Error::UnsupportedSecurityScheme)
                reason = QStringLiteral("the PDF uses an unsupported security scheme");
            else if (error == QPdfDocument::Error::InvalidFileFormat)
                reason = QStringLiteral("not a valid PDF file");
            return toolError(reason, {{"path", path}});
        }

        const int pageCount = doc.pageCount();
        const int fromPage = args.value("fromPage").toInt(1);
        if (fromPage < 1 || fromPage > pageCount)
            return toolError("fromPage is out of range", {{"pageCount", pageCount}});
        const int toPage = qBound(fromPage, args.value("toPage").toInt(fromPage + 9),
                                  qMin(pageCount, fromPage + 19));
        const bool render = args.value("render").toBool(false);

        // Text beyond this stays for the next call.
        const int maxChars = 64000;
        QJsonArray pages;
        int chars = 0;
        int page = fromPage;
        for (; page <= toPage; ++page) {
            const QString text = doc.getAllText(page - 1).text();
            if (!pages.isEmpty() && chars + text.size() > maxChars)
                break;
            chars += int(text.size());
            pages.append(QJsonObject{{"page", page}, {"text", text.left(maxChars)}});
        }
        // truncated: pages remain after the ones returned.
        QJsonObject payload{{"pageCount", pageCount}, {"pages", pages}, {"truncated", page <= pageCount}};
        if (page <= pageCount)
            payload["nextPage"] = page;
        QJsonObject result = toolOk(payload);

        if (render) {
            const int lastRendered = qMin(page - 1, fromPage + 4);
            for (int p = fromPage; p <= lastRendered; ++p) {
                QSizeF size = doc.pagePointSize(p - 1);
                if (size.isEmpty())
                    continue;
                size.scale(1200, 1200, Qt::KeepAspectRatio);
                const QImage rendered = doc.render(p - 1, size.toSize());
                // Pages render with a transparent background.
                QImage flat(rendered.size(), QImage::Format_RGB32);
                flat.fill(Qt::white);
                QPainter painter(&flat);
                painter.drawImage(0, 0, rendered);
                painter.end();
                toolAddImage(result, flat);
            }
        }
        return result;
    }
}

#endif

} // namespace Internal
} // namespace QtLLM

#endif
