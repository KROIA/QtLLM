#pragma once

// How well find_tools and app_help_search find what a model asks for (QL-25).
// Queries in the texts' own words must keep working; paraphrased queries are a
// measurement only: their hit@3 rate is printed, not asserted. The held-out
// paraphrases were written after the synonym list in KeywordSearch.h.

#include "UnitTest.h"
#include "QtLLM.h"
#include "FakeApi.h"
#include "AppKnowledge.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <functional>
#include <iostream>

class TST_ToolSearch : public UnitTest::Test
{
    TEST_CLASS(TST_ToolSearch)
public:
    TST_ToolSearch()
        : Test("TST_ToolSearch")
    {
        ADD_TEST(TST_ToolSearch::testFindToolsHitRate);
        ADD_TEST(TST_ToolSearch::testHelpSearchHitRate);
        ADD_TEST(TST_ToolSearch::testKeywordEdgeCases);
    }

private:
    struct Query
    {
        QString text;
        QString expected;
    };

    // Prints the misses and the rate, returns the number of hits.
    static int report(const char* label, const QList<Query>& queries, const QList<QStringList>& found)
    {
        int hits = 0;
        for (int i = 0; i < queries.size(); ++i) {
            const QStringList top = found.value(i).mid(0, 3);
            if (top.contains(queries[i].expected))
                ++hits;
            else
                std::cout << "  miss: \"" << queries[i].text.toStdString() << "\" -> "
                          << top.join(", ").toStdString() << " (want "
                          << queries[i].expected.toStdString() << ")\n";
        }
        std::cout << "[TST_ToolSearch] " << label << " hit@3: " << hits << "/" << queries.size()
                  << " = " << (queries.isEmpty() ? 0 : 100 * hits / queries.size()) << "%\n";
        return hits;
    }

    static QJsonObject ok(const QJsonObject&) { return QtLLM::toolOk(); }

    static void addAppTool(QtLLM::Client& client, const QString& name, const QString& title,
                           const QString& group, const QString& description)
    {
        QtLLM::Tool tool;
        tool.setName(name).setTitle(title).setGroup(group).setDescription(description);
        client.registerTool(tool, ok);
    }

    // One find_tools call per query, each with its own client and turn, so a
    // turn that ends early costs one query, not the rest; the names returned, in order.
    static QList<QStringList> runFindTools(const QList<Query>& queries)
    {
        QList<QStringList> found;
        for (const Query& query : queries)
            found.append(findTools(query.text));
        return found;
    }

    static QStringList findTools(const QString& query)
    {
        return names(findToolsResult(query, sampleTools));
    }

    // All built-in tools and the tools of a text editor with tables.
    static void sampleTools(QtLLM::Client& client)
    {
        QtLLM::BuiltinTools::registerTools(&client, QtLLM::BuiltinTools::allTools());
        addAppTool(client, "open_document", "Open document", "Document", "Open a document file in a new tab.");
        addAppTool(client, "save_document", "Save document", "Document", "Save the current document to its file.");
        addAppTool(client, "close_document", "Close document", "Document", "Close the current document tab. Unsaved changes are lost.");
        addAppTool(client, "export_pdf", "Export PDF", "Document", "Export the current document as a PDF file.");
        addAppTool(client, "print_document", "Print document", "Document", "Send the current document to a printer.");
        addAppTool(client, "send_email", "Send email", "Document", "Email the current document as an attachment to a recipient.");
        addAppTool(client, "word_count", "Word count", "Document", "Count the words, characters and pages of the current document.");
        addAppTool(client, "insert_table", "Insert table", "Tables", "Insert a table with the given number of rows and columns at the cursor.");
        addAppTool(client, "read_table_cells", "Read table cells", "Tables", "Return the values of a range of cells in the active table.");
        addAppTool(client, "set_cell_value", "Set cell value", "Tables", "Write a value or formula into one table cell.");
        addAppTool(client, "delete_rows", "Delete rows", "Tables", "Delete rows from the active table.");
        addAppTool(client, "sort_table", "Sort table", "Tables", "Sort the rows of the active table by one column.");
        addAppTool(client, "create_chart", "Create chart", "Tables", "Create a bar, line or pie chart from a range of table cells.");
        addAppTool(client, "insert_image", "Insert image", "Editing", "Insert an image file at the cursor position.");
        addAppTool(client, "set_font", "Set font", "Editing", "Change the font family and size of the selected text.");
        addAppTool(client, "find_text", "Find text", "Editing", "Search the document for a text and select the next occurrence.");
        addAppTool(client, "replace_text", "Replace text", "Editing", "Replace every occurrence of a text with another text.");
        addAppTool(client, "undo", "Undo", "Editing", "Undo the last edit.");
        addAppTool(client, "add_comment", "Add comment", "Editing", "Attach a review comment to the selected text.");
        addAppTool(client, "set_page_margins", "Set page margins", "Layout", "Set the page margins in millimetres.");
        addAppTool(client, "set_zoom", "Set zoom", "View", "Set the view zoom level in percent.");
    }

    // One turn: the model calls find_tools(query) on a client with `tools`, all deferred.
    static QJsonObject findToolsResult(const QString& query,
                                       const std::function<void(QtLLM::Client&)>& tools)
    {
        FakeApi api;
        api.replies.enqueue(FakeApi::toolUseReply("find_tools", QJsonObject{{"query", query}}));
        api.replies.enqueue(FakeApi::textReply("done"));

        QtLLM::Client client("key", api.url());
        tools(client);
        for (const QString& name : client.toolNames())
            client.setToolDeferred(name, true);

        bool done = false;
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString&) { done = true; });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString&) { done = true; });
        client.sendPrompt("search");
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&]() {
            if (done)
                loop.quit();
        });
        poll.start(10);
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        if (!done)
            loop.exec();

        // The second request carries the find_tools result as its last message.
        const QJsonArray messages = QJsonDocument::fromJson(api.messageBodies.value(1))
                                        .object()["messages"].toArray();
        const QJsonArray content = messages.at(messages.size() - 1).toObject()["content"].toArray();
        return QJsonDocument::fromJson(content.at(0).toObject()["content"].toString().toUtf8()).object();
    }

    static QStringList names(const QJsonObject& result)
    {
        QStringList found;
        for (const QJsonValue& match : result["matches"].toArray())
            found.append(match.toObject()["name"].toString());
        return found;
    }

    TEST_FUNCTION(testFindToolsHitRate)
    {
        TEST_START;

        const QList<Query> same = {
            {"export pdf", "export_pdf"},
            {"insert a table", "insert_table"},
            {"read table cells", "read_table_cells"},
            {"sort table by column", "sort_table"},
            {"replace text", "replace_text"},
            {"count words", "word_count"},
            {"set page margins", "set_page_margins"},
            {"create a chart from table cells", "create_chart"},
            {"read clipboard", "clipboard_read"},
            {"list directory", "list_directory"},
            {"current date and time", "current_datetime"},
            {"open url in browser", "open_url"},
            {"pick a color", "pick_color"},
        };
        const QList<Query> paraphrased = {
            {"remove some lines from the table", "delete_rows"},
            {"make the text bigger", "set_font"},
            {"how many words does it have", "word_count"},
            {"add a picture", "insert_image"},
            {"draw a graph of the numbers", "create_chart"},
            {"choose a colour", "pick_color"},
            {"copy something so I can paste it", "clipboard_write"},
            {"what time is it", "current_datetime"},
            {"let the user browse for a file", "file_dialog"},
            {"revert my last change", "undo"},
            {"show a website", "open_url"},
            {"stop the periodic counter", "cancel_repeating_task"},
            {"which operating system am I on", "system_info"},
        };
        const QList<Query> heldOut = {
            {"load a file from disk", "open_document"},
            {"store my work", "save_document"},
            {"turn this into a pdf", "export_pdf"},
            {"put a photo in the document", "insert_image"},
            {"enlarge the view", "set_zoom"},
            {"look up a word in the text", "find_text"},
            {"how late is it", "current_datetime"},
            {"terminate the repeating job", "cancel_repeating_task"},
            {"note for reviewers on this paragraph", "add_comment"},
            {"mail the document to a colleague", "send_email"},
            {"make a plot", "create_chart"},
            {"give me the files in a folder", "list_directory"},
        };

        const QList<Query> all = same + paraphrased + heldOut;
        const QList<QStringList> found = runFindTools(all);
        TEST_COMPARE(found.size(), all.size());

        const int sameHits = report("find_tools same words", same, found.mid(0, same.size()));
        report("find_tools paraphrased", paraphrased, found.mid(same.size(), paraphrased.size()));
        report("find_tools paraphrased, held out", heldOut, found.mid(same.size() + paraphrased.size()));
        TEST_COMPARE(sameHits, int(same.size()));
    }

    TEST_FUNCTION(testHelpSearchHitRate)
    {
        TEST_START;

        QtLLM::Client client("key");
        QtLLM::AppKnowledge knowledge(&client);
        knowledge.addTopic("export-pdf", "Exporting to PDF", "Use File > Export > PDF. Choose the page range and whether comments are included. Fonts are embedded.", {"print to file"});
        knowledge.addTopic("shortcuts", "Keyboard shortcuts", "Ctrl+S saves, Ctrl+Z undoes, Ctrl+F opens the search bar, Ctrl+P prints. Shortcuts can be changed under Settings > Keys.", {"hotkeys"});
        knowledge.addTopic("tables", "Working with tables", "Insert a table from the Insert menu. Drag a column border to resize it. Right-click a row to delete it or add one above.");
        knowledge.addTopic("charts", "Charts", "Select table cells and choose Insert > Chart. Bar, line and pie charts are available; the chart updates when the cells change.");
        knowledge.addTopic("templates", "Document templates", "New documents can start from a template. Save any document as a template with File > Save as template.");
        knowledge.addTopic("collaboration", "Sharing and comments", "Share a document with colleagues by link. Comments appear in the margin; resolve them when done.");
        knowledge.addTopic("autosave", "Autosave and recovery", "The application saves a backup every five minutes. After a crash it offers to restore the backup on the next start.");
        knowledge.addTopic("printing", "Printing", "File > Print sends the document to a printer. Set paper size, orientation and the number of copies in the print dialog.");
        knowledge.addTopic("styles", "Text styles and fonts", "Apply a paragraph style from the Styles panel. Font family and size of selected text are set in the toolbar.");
        knowledge.addTopic("licensing", "License and activation", "Enter the license key under Help > Activate. One license covers two computers.", {"serial", "key"});
        knowledge.addTopic("spellcheck", "Spell checking", "Misspelled words are underlined in red. Right-click a word for suggestions; add words to the personal dictionary.");

        const QList<Query> same = {
            {"export pdf", "export-pdf"},
            {"keyboard shortcuts", "shortcuts"},
            {"autosave recovery", "autosave"},
            {"license activation", "licensing"},
            {"spell checking", "spellcheck"},
            {"document templates", "templates"},
        };
        const QList<Query> paraphrased = {
            {"my program crashed, can I get my work back", "autosave"},
            {"how do I share a file with my coworkers", "collaboration"},
            {"where do I type in my product key", "licensing"},
            {"change the typeface", "styles"},
            {"make a diagram", "charts"},
            {"hotkey to save", "shortcuts"},
        };
        const QList<Query> heldOut = {
            {"lost my work after a power cut", "autosave"},
            {"how do I enter my serial number", "licensing"},
            {"red squiggly lines under words", "spellcheck"},
            {"start from a ready made layout", "templates"},
            {"paper size and copies", "printing"},
            {"resize a column", "tables"},
        };

        auto search = [&](const QList<Query>& queries) {
            QList<QStringList> found;
            for (const Query& query : queries) {
                QStringList ids;
                for (const QJsonValue& topic : knowledge.search({{"query", query.text}})["topics"].toArray())
                    ids.append(topic.toObject()["id"].toString());
                found.append(ids);
            }
            return found;
        };

        const int sameHits = report("app_help_search same words", same, search(same));
        report("app_help_search paraphrased", paraphrased, search(paraphrased));
        report("app_help_search paraphrased, held out", heldOut, search(heldOut));
        TEST_COMPARE(sameHits, int(same.size()));
    }

    // Words of any script, short terms, and stems that must not run together.
    TEST_FUNCTION(testKeywordEdgeCases)
    {
        TEST_START;

        // Hex escapes split before "e", which would continue the escape.
        const QString groesse = QString::fromUtf8("Gr\xC3\xB6\xC3\x9F") + "e";
        const QString aendert = QString::fromUtf8("\xC3\x84") + "ndert";
        auto tools = [&](QtLLM::Client& client) {
            addAppTool(client, "resize_window", "Fenster", "Ansicht", aendert + " die " + groesse + " des Fensters.");
            addAppTool(client, "render_3d", "Render 3D", "View", "Render the 3D view of the model.");
            addAppTool(client, "ask_ai", "Ask AI", "Assistant", "Ask the AI assistant a question.");
            addAppTool(client, "check_address", "Check address", "Forms",
                       "Check that a postal address is complete; does nothing when it is not.");
            addAppTool(client, "add_note", "Add note", "Editing", "Attach a note to the selection.");
            addAppTool(client, "draw_frame", "Draw frame", "Editing", "Draws a box around a widget.");
            addAppTool(client, "apply_template", "Apply template", "Document", "Start a document using a template.");
            addAppTool(client, "change_case", "Change case", "Editing", "Change the case of the selected text.");
        };

        const QJsonObject german = findToolsResult(groesse, tools);
        TEST_ASSERT(names(german).contains("resize_window"));

        // A short term is a word, not an empty query that lists every tool.
        const QJsonObject threeD = findToolsResult("3d", tools);
        TEST_ASSERT(names(threeD).contains("render_3d"));
        TEST_ASSERT(!threeD.contains("tools"));
        const QJsonObject ai = findToolsResult("AI", tools);
        TEST_ASSERT(names(ai).contains("ask_ai"));
        TEST_ASSERT(!ai.contains("tools"));

        // "note" is not "not", "add" is not "address".
        const QStringList note = names(findToolsResult("add a note", tools));
        TEST_ASSERT(note.contains("add_note"));
        TEST_ASSERT(!note.contains("check_address"));

        // Short singular and plural meet (QL-31): "boxes" finds "box", "use" and
        // "uses" find "using". "notes" is not "not", "thing" is not "the".
        TEST_ASSERT(names(findToolsResult("boxes", tools)).contains("draw_frame"));
        TEST_ASSERT(names(findToolsResult("use", tools)).contains("apply_template"));
        TEST_ASSERT(names(findToolsResult("uses", tools)).contains("apply_template"));
        const QStringList notes = names(findToolsResult("notes", tools));
        TEST_ASSERT(notes.contains("add_note"));
        TEST_ASSERT(!notes.contains("check_address"));
        TEST_ASSERT(names(findToolsResult("thing", tools)).isEmpty());
        // "-ses" plurals keep their "-se" singular: "cases" is "case", not "cas".
        TEST_ASSERT(names(findToolsResult("cases", tools)).contains("change_case"));

        QtLLM::Client client("key");
        QtLLM::AppKnowledge knowledge(&client);
        knowledge.addTopic("window", "Fenster", "Die " + groesse + " des Fensters " + aendert.toLower()
                                                    + " man im Menu Ansicht.");
        knowledge.addTopic("printing", "Printing", "File > Print sends the document to a printer.");
        knowledge.addTopic("comments", "Comments", "Nothing is sent until you share. " + QString(300, 'x')
                                                       + " Add a note for reviewers.");
        auto ids = [&](const QString& query) {
            QStringList found;
            for (const QJsonValue& topic : knowledge.search({{"query", query}})["topics"].toArray())
                found.append(topic.toObject()["id"].toString());
            return found;
        };
        TEST_COMPARE(ids(groesse), QStringList{"window"});
        TEST_ASSERT(ids("3d").isEmpty());
        // The excerpt starts at the word that matched, not inside "nothing".
        const QJsonArray found = knowledge.search({{"query", "note"}})["topics"].toArray();
        TEST_COMPARE(found.size(), 1);
        TEST_ASSERT(found.at(0).toObject()["excerpt"].toString().contains("note for reviewers"));
    }
};

TEST_INSTANTIATE(TST_ToolSearch);
