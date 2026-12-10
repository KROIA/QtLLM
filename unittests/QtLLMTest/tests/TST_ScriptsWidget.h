#pragma once

// The Scripts tab (ScriptsWidget), the script editor (ScriptEditorDialog) and
// the Scripts tab of the Settings dialog.
//
// Widgets are found by object name:
//   tab:    scripthost_scriptsEnabled, scripthost_scriptsEnabledHint, scripthost_scriptsApproval,
//           scripthost_scriptsApprovalHint, scripthost_scriptsTable, scripthost_scriptsNew,
//           scripthost_scriptsDelete, scripthost_scriptsMethod_<name>, scripthost_scriptsRuns,
//           scripthost_scriptsRunDetails, scripthost_scriptsRunsClear
//   editor: scripthost_scriptEditorName, scripthost_scriptEditorCode, scripthost_scriptEditorArgs,
//           scripthost_scriptEditorStatus, scripthost_scriptEditorRun, scripthost_scriptEditorStep,
//           scripthost_scriptEditorContinue, scripthost_scriptEditorStop, scripthost_scriptEditorSave,
//           scripthost_scriptEditorCalls, scripthost_scriptEditorOutput,
//           scripthost_scriptEditorReference, scripthost_scriptEditorReferenceSearch

#include "UnitTest.h"
#include "QtLLM.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTimer>
#include <QTreeWidget>
#include <functional>

class TST_ScriptsWidget : public UnitTest::Test
{
    TEST_CLASS(TST_ScriptsWidget)
public:
    TST_ScriptsWidget()
        : Test("TST_ScriptsWidget")
    {
        ADD_TEST(TST_ScriptsWidget::testSwitchesArePending);
        ADD_TEST(TST_ScriptsWidget::testLockedSwitches);
        ADD_TEST(TST_ScriptsWidget::testMethodChecks);
        ADD_TEST(TST_ScriptsWidget::testScriptList);
        ADD_TEST(TST_ScriptsWidget::testEditorCheckAndRun);
        ADD_TEST(TST_ScriptsWidget::testEditorDebug);
        ADD_TEST(TST_ScriptsWidget::testEditorReference);
        ADD_TEST(TST_ScriptsWidget::testRuns);
        ADD_TEST(TST_ScriptsWidget::testSettingsDialogTab);
        ADD_TEST(TST_ScriptsWidget::testSettingsDialogTabSurvivesEngineSwap);
    }

private:
    static bool spin(const std::function<bool()>& condition, int timeoutMs = 10000)
    {
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&]() {
            if (condition())
                loop.quit();
        });
        poll.start(5);
        QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
        if (!condition())
            loop.exec();
        return condition();
    }

    // Six objects with an age; one method that changes something.
    struct Db
    {
        QMap<QString, QJsonObject> objects;
        Db()
        {
            for (int i = 1; i <= 6; ++i) {
                const QString id = QString("o%1").arg(i);
                objects.insert(id, QJsonObject{{"id", id}, {"age", i * 10}, {"status", "active"}});
            }
        }
    };

    static void registerDb(QtLLM::Scripting& scripting, Db& db)
    {
        QtLLM::ScriptMethod list("db.list");
        list.setDescription("Lists the ids of all objects.").setGroup("Database").setReadOnly(true)
            .setReturns("array", "The ids", QJsonArray{"o1", "o2"});
        scripting.registerMethod(list, [&db](const QJsonObject&) -> QJsonValue {
            return QJsonArray::fromStringList(db.objects.keys());
        });

        QtLLM::ScriptMethod read("db.read");
        read.setDescription("Reads one object.").setGroup("Database").setReadOnly(true)
            .addParameter("id", "string", "Object id")
            .setReturns("object", "The object", QJsonObject{{"id", "o1"}, {"age", 3}});
        scripting.registerMethod(read, [&db](const QJsonObject& args) -> QJsonValue {
            return db.objects.value(args["id"].toString());
        });

        QtLLM::ScriptMethod setStatus("db.setStatus");
        setStatus.setDescription("Sets the status of an object.").setGroup("Database")
            .addParameter("id", "string", "Object id")
            .addParameter("status", "string", "New status")
            .setReturns("object", "", QJsonObject{{"changed", true}});
        scripting.registerMethod(setStatus, [&db](const QJsonObject& args) -> QJsonValue {
            db.objects[args["id"].toString()]["status"] = args["status"].toString();
            return QJsonObject{{"changed", true}};
        });
    }

    static QJsonObject runScript(QtLLM::Scripting& scripting, const QString& code,
                                 const QtLLM::Scripting::RunOptions& options = QtLLM::Scripting::RunOptions())
    {
        QJsonObject result;
        bool done = false;
        scripting.run(code, options, [&](const QJsonObject& r) {
            result = r;
            done = true;
        });
        spin([&]() { return done; });
        return result;
    }

    // The method names in the editor's reference, without the namespace rows.
    static QStringList referenceMethods(QTreeWidget* tree)
    {
        QStringList names;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            for (int j = 0; j < tree->topLevelItem(i)->childCount(); ++j)
                names << tree->topLevelItem(i)->child(j)->text(0);
        }
        return names;
    }

    static void writeFile(const QString& path, const QByteArray& text)
    {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))
            file.write(text);
    }

    TEST_FUNCTION(testSwitchesArePending)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);

        // Nothing bound: nothing to switch.
        QtLLM::ScriptsWidget widget;
        auto* enabled = widget.findChild<QCheckBox*>("scripthost_scriptsEnabled");
        auto* approval = widget.findChild<QCheckBox*>("scripthost_scriptsAsk_new_changing");
        TEST_ASSERT(enabled && approval);
        TEST_ASSERT(!enabled->isEnabled());

        widget.setScripting(&scripting);
        TEST_ASSERT(widget.scripting() == &scripting);
        TEST_ASSERT(enabled->isEnabled());
        TEST_ASSERT(enabled->isChecked());
        TEST_ASSERT(!approval->isChecked());
        int changes = 0;
        QObject::connect(&widget, &QtLLM::ScriptsWidget::changed, [&]() { ++changes; });

        // Pending until apply().
        enabled->click();
        approval->click();
        TEST_COMPARE(changes, 2);
        TEST_ASSERT(scripting.isEnabled());
        TEST_ASSERT(!scripting.isApprovalRequired(QtLLM::Scripting::ScriptKind::NewChanging));
        widget.refresh();                                   // pending choices survive a refresh
        TEST_ASSERT(!enabled->isChecked());
        widget.apply();
        TEST_ASSERT(!scripting.isEnabled());
        TEST_ASSERT(scripting.isApprovalRequired(QtLLM::Scripting::ScriptKind::NewChanging));

        // Dropped by revert().
        enabled->click();
        TEST_ASSERT(enabled->isChecked());
        widget.revert();
        TEST_ASSERT(!enabled->isChecked());
        TEST_ASSERT(!scripting.isEnabled());

        // The application changes it: the tab follows.
        scripting.setEnabled(true);
        TEST_ASSERT(enabled->isChecked());
        scripting.setApproval(QtLLM::Scripting::Approval::Never);
        TEST_ASSERT(!approval->isChecked());

        // At once, for a settings page without an Apply button.
        widget.setApplyImmediately(true);
        enabled->click();
        TEST_ASSERT(!scripting.isEnabled());
    }

    TEST_FUNCTION(testLockedSwitches)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);
        scripting.setEnabledUserConfigurable(false);
        scripting.setApproval(QtLLM::Scripting::Approval::Always);
        scripting.setApprovalUserConfigurable(false);
        scripting.setMethodEnabled("db.setStatus", false);
        scripting.setMethodUserConfigurable("db.setStatus", false);

        QtLLM::ScriptsWidget widget;
        widget.setScripting(&scripting);
        auto* enabled = widget.findChild<QCheckBox*>("scripthost_scriptsEnabled");
        auto* approval = widget.findChild<QCheckBox*>("scripthost_scriptsAsk_new_changing");
        TEST_ASSERT(!enabled->isEnabled());
        TEST_ASSERT(!widget.findChild<QLabel*>("scripthost_scriptsEnabledHint")->isHidden());
        TEST_ASSERT(!approval->isEnabled());
        TEST_ASSERT(!widget.findChild<QLabel*>("scripthost_scriptsApprovalHint")->isHidden());
        TEST_ASSERT(approval->isChecked());
        auto* locked = widget.findChild<QCheckBox*>("scripthost_scriptsMethod_db.setStatus");
        TEST_ASSERT(locked && !locked->isEnabled() && !locked->isChecked());

        // Even switched behind the disabled controls' back, nothing changes.
        enabled->setChecked(false);
        approval->setChecked(false);
        locked->setChecked(true);
        widget.apply();
        TEST_ASSERT(scripting.isEnabled());
        TEST_ASSERT(scripting.isApprovalRequired(QtLLM::Scripting::ScriptKind::NewChanging));
        TEST_ASSERT(!scripting.isMethodEnabled("db.setStatus"));
        TEST_ASSERT(enabled->isChecked());                  // shows the real state again

        // Unlocked: the hint goes.
        scripting.setEnabledUserConfigurable(true);
        TEST_ASSERT(enabled->isEnabled());
        TEST_ASSERT(widget.findChild<QLabel*>("scripthost_scriptsEnabledHint")->isHidden());

        // Locked methods can be left out.
        widget.setLockedVisible(false);
        TEST_ASSERT(widget.findChild<QCheckBox*>("scripthost_scriptsMethod_db.setStatus") == nullptr);
        TEST_ASSERT(widget.findChild<QCheckBox*>("scripthost_scriptsMethod_db.read") != nullptr);
    }

    TEST_FUNCTION(testMethodChecks)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);

        QtLLM::ScriptsWidget widget;
        widget.setScripting(&scripting);
        auto method = [&](const QString& name) {
            return widget.findChild<QCheckBox*>("scripthost_scriptsMethod_" + name);
        };
        TEST_ASSERT(method("db.read") && method("db.read")->isChecked() && method("db.read")->isEnabled());
        TEST_ASSERT(method("log") != nullptr);                          // built in
        TEST_ASSERT(method("db.read")->toolTip().contains("db.read(id: string)"));
        TEST_ASSERT(method("db.read")->toolTip().contains("Reads one object."));

        method("db.read")->click();
        TEST_ASSERT(scripting.isMethodEnabled("db.read"));
        // A method arriving meanwhile rebuilds the list; the pending choice stays.
        QtLLM::ScriptMethod extra("db.count");
        extra.setGroup("Database").setReadOnly(true).setReturns("number");
        scripting.registerMethod(extra, [](const QJsonObject&) -> QJsonValue { return 6; });
        TEST_ASSERT(method("db.count") != nullptr);
        TEST_ASSERT(!method("db.read")->isChecked());
        widget.apply();
        TEST_ASSERT(!scripting.isMethodEnabled("db.read"));
        TEST_ASSERT(scripting.isMethodEnabled("db.list"));
    }

    TEST_FUNCTION(testScriptList)
    {
        TEST_START;

        QTemporaryDir userDir, shippedDir;
        TEST_ASSERT(userDir.isValid() && shippedDir.isValid());
        writeFile(shippedDir.path() + "/count.js",
                  "// @name Count objects\n// @description Counts the objects.\n\nreturn db.list().length;\n");
        QtLLM::ScriptLibrary library;
        library.setDirectory(userDir.path() + "/scripts");
        library.addReadOnlyDirectory(shippedDir.path());
        QtLLM::ScriptLibrary::Script mine;
        mine.name = "Oldest";
        mine.description = "Finds the oldest object.";
        mine.code = "return 1;";
        mine.origin = "user";
        TEST_ASSERT(library.save(mine));

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);

        QtLLM::ScriptsWidget widget;
        widget.setScripting(&scripting);
        auto* table = widget.findChild<QTableWidget*>("scripthost_scriptsTable");
        TEST_ASSERT(table);
        TEST_ASSERT(table->isHidden());                     // no library yet
        TEST_ASSERT(!widget.findChild<QLabel*>("scripthost_scriptsNoLibrary")->isHidden());

        scripting.setLibrary(&library);
        TEST_ASSERT(!table->isHidden());
        TEST_COMPARE(table->rowCount(), 2);
        TEST_COMPARE(table->item(0, 0)->text(), QString("Count objects"));
        TEST_ASSERT(table->item(0, 2)->text().contains("read-only"));
        TEST_COMPARE(table->item(1, 0)->text(), QString("Oldest"));
        TEST_COMPARE(table->item(1, 2)->text(), QString("user"));

        auto* deleteButton = widget.findChild<QPushButton*>("scripthost_scriptsDelete");
        table->selectRow(0);
        TEST_ASSERT(!deleteButton->isEnabled());            // shipped scripts stay
        table->selectRow(1);
        TEST_ASSERT(deleteButton->isEnabled());

        widget.resize(720, 420);
        if (qEnvironmentVariableIsSet("QTLLM_TEST_GRABS"))
            widget.grab().save(qEnvironmentVariable("QTLLM_TEST_GRABS") + "/scripts_tab.png");

        // A shipped script opens read-only.
        QtLLM::ScriptEditorDialog* viewer = widget.editScript("Count objects");
        TEST_ASSERT(viewer && viewer->isReadOnly());
        TEST_ASSERT(!viewer->findChild<QPushButton*>("scripthost_scriptEditorSave")->isEnabled());
        TEST_COMPARE(viewer->script().code, QString("return db.list().length;"));
        delete viewer;

        // New -> editor -> Save: the file is there and listed.
        QtLLM::ScriptEditorDialog* editor = widget.newScript();
        TEST_ASSERT(editor);
        TEST_ASSERT(!editor->save(false));                  // no name yet
        editor->findChild<QLineEdit*>("scripthost_scriptEditorName")->setText("Archive all");
        editor->findChild<QPlainTextEdit*>("scripthost_scriptEditorCode")
            ->setPlainText("for (const id of db.list())\n    db.setStatus(id, 'archived');\nreturn 1;");
        TEST_ASSERT(editor->save(false));
        delete editor;
        TEST_ASSERT(QFile::exists(userDir.path() + "/scripts/archive-all.js"));
        TEST_COMPARE(library.script("Archive all").origin, QString("user"));
        TEST_COMPARE(table->rowCount(), 3);

        // Duplicating a shipped script makes an editable copy.
        editor = widget.duplicateScript("Count objects");
        TEST_ASSERT(editor && !editor->isReadOnly());
        TEST_ASSERT(editor->save(false));
        delete editor;
        TEST_ASSERT(library.contains("Count objects (copy)"));
        TEST_ASSERT(!library.script("Count objects (copy)").readOnly);

        // Delete removes the file; shipped ones cannot be deleted.
        TEST_ASSERT(widget.deleteScript("Archive all", false));
        TEST_ASSERT(!QFile::exists(userDir.path() + "/scripts/archive-all.js"));
        TEST_ASSERT(!widget.deleteScript("Count objects", false));
        TEST_COMPARE(table->rowCount(), 3);

        // The application does not let the user edit scripts.
        scripting.setUserMayEditScripts(false);
        TEST_ASSERT(!widget.findChild<QPushButton*>("scripthost_scriptsNew")->isEnabled());
        TEST_ASSERT(widget.newScript() == nullptr);
        TEST_ASSERT(widget.duplicateScript("Oldest") == nullptr);
        TEST_ASSERT(!widget.deleteScript("Oldest", false));
        TEST_ASSERT(library.contains("Oldest"));
        viewer = widget.editScript("Oldest");
        TEST_ASSERT(viewer && viewer->isReadOnly());
        TEST_ASSERT(!viewer->save(false));
        delete viewer;
    }

    TEST_FUNCTION(testEditorCheckAndRun)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);

        QtLLM::ScriptEditorDialog editor(&scripting);
        auto* code = editor.findChild<QPlainTextEdit*>("scripthost_scriptEditorCode");
        auto* status = editor.findChild<QLabel*>("scripthost_scriptEditorStatus");
        auto* output = editor.findChild<QPlainTextEdit*>("scripthost_scriptEditorOutput");
        auto* runButton = editor.findChild<QPushButton*>("scripthost_scriptEditorRun");
        TEST_ASSERT(code && status && output && runButton);

        // Check: the error and its line.
        code->setPlainText("const ids = db.list();\nreturn db.nothing(ids);");
        TEST_ASSERT(!editor.checkScript());
        TEST_COMPARE(editor.errorLine(), 2);
        TEST_ASSERT(status->text().contains("db.nothing"));
        code->setPlainText("log('hello');\nreturn db.list().length;");
        TEST_ASSERT(editor.checkScript());
        TEST_COMPARE(editor.errorLine(), 0);
        TEST_ASSERT(status->text().contains("db.list"));

        // Arguments that are not a JSON object are not sent.
        auto* args = editor.findChild<QLineEdit*>("scripthost_scriptEditorArgs");
        args->setText("{days: 3");
        TEST_ASSERT(!editor.runScript());
        TEST_ASSERT(status->text().contains("JSON"));
        args->setText("{\"days\": 3}");

        // Run: log and result in the output.
        TEST_ASSERT(editor.runScript());
        TEST_ASSERT(spin([&]() { return !editor.isOwnRunActive(); }));
        TEST_ASSERT(output->toPlainText().contains("hello"));
        TEST_ASSERT(output->toPlainText().contains("\"result\": 6"));
        TEST_ASSERT(runButton->isEnabled());

        // A runtime error marks its line.
        code->setPlainText("let x = 1;\nlet y = 2;\nthrow new Error('broken');");
        TEST_ASSERT(editor.runScript());
        TEST_ASSERT(spin([&]() { return !editor.isOwnRunActive(); }));
        TEST_COMPARE(editor.errorLine(), 3);

        // Another run (the assistant's) goes on beside this window's and does
        // not reach it; only Debug is refused while that one is in the debugger.
        QtLLM::Scripting::RunOptions foreign;
        foreign.debug = true;
        foreign.stepFromStart = true;
        bool foreignDone = false;
        bool paused = false;
        auto pausedConnection = QObject::connect(&scripting, &QtLLM::Scripting::runPaused, [&]() { paused = true; });
        scripting.run("return db.list().length;", foreign, [&](const QJsonObject&) { foreignDone = true; });
        TEST_ASSERT(spin([&]() { return paused; }));
        TEST_ASSERT(runButton->isEnabled());
        TEST_ASSERT(!editor.debugScript());
        TEST_ASSERT(editor.runScript());
        TEST_ASSERT(spin([&]() { return !editor.isOwnRunActive(); }));
        TEST_ASSERT(!foreignDone);
        TEST_COMPARE(editor.findChild<QTableWidget*>("scripthost_scriptEditorCalls")->rowCount(), 0);
        TEST_COMPARE(editor.pausedLine(), 0);
        scripting.stopAll();
        TEST_ASSERT(spin([&]() { return foreignDone; }));
        QObject::disconnect(pausedConnection);
        TEST_ASSERT(runButton->isEnabled());
    }

    TEST_FUNCTION(testEditorDebug)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);

        QtLLM::ScriptEditorDialog editor(&scripting);
        QtLLM::ScriptLibrary::Script script;
        script.name = "Sum of ages";
        script.code =
            "const ids = db.list();\n"              // 1
            "const first = db.read(ids[0]);\n"      // 2
            "let n = 0;\n"                          // 3
            "for (const id of ids)\n"               // 4
            "    n += db.read(id).age;\n"           // 5
            "return n;\n";                          // 6
        editor.setScript(script);
        auto* calls = editor.findChild<QTableWidget*>("scripthost_scriptEditorCalls");
        auto* step = editor.findChild<QPushButton*>("scripthost_scriptEditorStep");
        auto* stop = editor.findChild<QPushButton*>("scripthost_scriptEditorStop");
        auto* runButton = editor.findChild<QPushButton*>("scripthost_scriptEditorRun");
        TEST_ASSERT(calls && step && stop && runButton);
        TEST_ASSERT(!step->isEnabled());

        // Stops before the first statement: nothing called yet, nothing declared yet.
        auto* variables = editor.findChild<QTableWidget*>("scripthost_scriptEditorVariables");
        auto variable = [variables](const QString& name) {
            for (int row = 0; row < variables->rowCount(); ++row) {
                if (variables->item(row, 0)->text() == name)
                    return variables->item(row, 1)->text();
            }
            return QString("(none)");
        };
        TEST_ASSERT(editor.debugScript());
        TEST_ASSERT(spin([&]() { return editor.pausedLine() == 1; }));
        TEST_ASSERT(step->isEnabled());
        TEST_ASSERT(stop->isEnabled());
        TEST_ASSERT(!runButton->isEnabled());
        TEST_COMPARE(calls->rowCount(), 0);
        TEST_COMPARE(variable("args"), QString("{}"));
        TEST_COMPARE(variable("ids"), QString("(none)"));

        // One statement further: the call of line 1 is made, its value in `ids`.
        editor.step();
        TEST_ASSERT(spin([&]() { return editor.pausedLine() == 2; }));
        TEST_COMPARE(calls->rowCount(), 1);
        TEST_COMPARE(calls->item(0, 1)->text(), QString("db.list()"));
        TEST_ASSERT(calls->item(0, 2)->text().startsWith("[\"o1\""));
        TEST_ASSERT(variable("ids").startsWith("[\"o1\""));

        // On to the next call: the one of this line.
        editor.stepToCall();
        TEST_ASSERT(spin([&]() { return calls->rowCount() == 2; }));
        TEST_COMPARE(editor.pausedLine(), 2);
        TEST_ASSERT(calls->item(1, 1)->text().contains("about to call db.read(\"o1\")"));

        editor.resize(1000, 700);
        if (qEnvironmentVariableIsSet("QTLLM_TEST_GRABS"))
            editor.grab().save(qEnvironmentVariable("QTLLM_TEST_GRABS") + "/script_editor.png");

        // A breakpoint set while running takes effect.
        editor.toggleBreakpoint(5);
        TEST_ASSERT(editor.breakpoints().contains(5));
        editor.continueRun();
        TEST_ASSERT(spin([&]() { return editor.pausedLine() == 5; }));
        TEST_COMPARE(variable("n"), QString("0"));
        TEST_COMPARE(variable("id"), QString("\"o1\""));
        editor.toggleBreakpoint(5);
        TEST_ASSERT(editor.breakpoints().isEmpty());
        editor.continueRun();
        TEST_ASSERT(spin([&]() { return !editor.isOwnRunActive(); }));
        TEST_COMPARE(calls->rowCount(), 8);                 // list, read, six reads
        TEST_ASSERT(editor.findChild<QPlainTextEdit*>("scripthost_scriptEditorOutput")->toPlainText().contains("210"));
        TEST_ASSERT(!step->isEnabled());

        // Closing the window stops its run.
        TEST_ASSERT(editor.debugScript());
        TEST_ASSERT(spin([&]() { return editor.pausedLine() == 1; }));
        editor.reject();
        TEST_ASSERT(spin([&]() { return !scripting.isRunning(); }));
        TEST_COMPARE(scripting.runs().last().result["phase"].toString(), QString("cancelled"));

        // Without the debugger there are no debug buttons.
        scripting.setDebuggerEnabled(false);
        TEST_ASSERT(step->isHidden());
        TEST_ASSERT(editor.findChild<QPushButton*>("scripthost_scriptEditorDebug")->isHidden());
        TEST_ASSERT(!editor.debugScript());
    }

    TEST_FUNCTION(testEditorReference)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);
        scripting.setMethodEnabled("db.setStatus", false);

        QtLLM::ScriptEditorDialog editor(&scripting);
        auto* tree = editor.findChild<QTreeWidget*>("scripthost_scriptEditorReference");
        auto* search = editor.findChild<QLineEdit*>("scripthost_scriptEditorReferenceSearch");
        TEST_ASSERT(tree && search);
        QStringList names = referenceMethods(tree);
        TEST_ASSERT(names.contains("db.read"));
        TEST_ASSERT(names.contains("log"));
        TEST_ASSERT(!names.contains("db.setStatus"));       // disabled: not offered

        scripting.setMethodEnabled("db.setStatus", true);
        TEST_ASSERT(referenceMethods(tree).contains("db.setStatus"));

        search->setText("read");
        names = referenceMethods(tree);
        TEST_COMPARE(int(names.size()), 1);
        TEST_COMPARE(names.first(), QString("db.read"));

        // Selecting shows the declaration; a double click inserts a call.
        QTreeWidgetItem* item = tree->topLevelItem(0)->child(0);
        tree->setCurrentItem(item);
        TEST_ASSERT(editor.findChild<QPlainTextEdit*>("scripthost_scriptEditorReferenceText")
                        ->toPlainText().contains("read(id: string)"));
        auto* code = editor.findChild<QPlainTextEdit*>("scripthost_scriptEditorCode");
        code->setPlainText("const o = ");
        code->moveCursor(QTextCursor::End);
        emit tree->itemDoubleClicked(item, 0);
        TEST_COMPARE(code->toPlainText(), QString("const o = db.read(id)"));
    }

    TEST_FUNCTION(testRuns)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        Db db;
        registerDb(scripting, db);

        QtLLM::ScriptsWidget widget;
        widget.setScripting(&scripting);
        auto* runs = widget.findChild<QTableWidget*>("scripthost_scriptsRuns");
        auto* details = widget.findChild<QPlainTextEdit*>("scripthost_scriptsRunDetails");
        TEST_ASSERT(runs && details);
        TEST_COMPARE(runs->rowCount(), 0);

        runScript(scripting, "log('first');\nreturn 1;");
        QtLLM::Scripting::RunOptions options;
        options.name = "Second";
        options.dryRun = true;
        options.args = QJsonObject{{"days", 3}};
        runScript(scripting, "return db.nothing();", options);

        // Newest first.
        TEST_COMPARE(runs->rowCount(), 2);
        TEST_COMPARE(runs->item(0, 1)->text(), QString("Second"));
        TEST_COMPARE(runs->item(0, 3)->text(), QString("yes"));
        TEST_ASSERT(runs->item(0, 4)->text().startsWith("error"));
        TEST_COMPARE(runs->item(1, 1)->text(), QString("(unsaved)"));
        TEST_COMPARE(runs->item(1, 2)->text(), QString("the user"));
        TEST_COMPARE(runs->item(1, 4)->text(), QString("ok"));

        runs->selectRow(1);
        TEST_ASSERT(details->toPlainText().contains("log('first');"));
        TEST_ASSERT(details->toPlainText().contains("first"));
        runs->selectRow(0);
        TEST_ASSERT(details->toPlainText().contains("\"days\": 3"));
        TEST_ASSERT(details->toPlainText().contains("db.nothing"));

        widget.findChild<QPushButton*>("scripthost_scriptsRunsClear")->click();
        TEST_COMPARE(runs->rowCount(), 0);
        TEST_ASSERT(details->toPlainText().isEmpty());
    }

    TEST_FUNCTION(testSettingsDialogTab)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::Scripting scripting(&client);
        using Tab = QtLLM::SettingsDialog::Tab;

        QtLLM::SettingsDialog dialog;
        TEST_ASSERT(dialog.scriptsWidget() != nullptr);
        TEST_ASSERT(!dialog.isTabVisible(Tab::Scripts));    // nothing bound
        dialog.setScripting(&scripting);
        TEST_ASSERT(dialog.isTabVisible(Tab::Scripts));
        TEST_ASSERT(dialog.scriptsWidget()->scripting() == &scripting);
        auto* tabs = dialog.findChild<QTabWidget*>("qtllm_settingsTabs");
        TEST_COMPARE(tabs->tabText(tabs->indexOf(dialog.toolSettingsWidget()) + 1), QString("Scripts"));

        // The application's choice wins over binding.
        dialog.setTabVisible(Tab::Scripts, false);
        TEST_ASSERT(!dialog.isTabVisible(Tab::Scripts));
        dialog.setScripting(&scripting);
        TEST_ASSERT(!dialog.isTabVisible(Tab::Scripts));
        dialog.setTabVisible(Tab::Scripts, true);
        TEST_ASSERT(dialog.isTabVisible(Tab::Scripts));
        dialog.setScripting(nullptr);
        TEST_ASSERT(!dialog.isTabVisible(Tab::Scripts));
        dialog.setScripting(&scripting);

        // The other tabs are still addressed right.
        dialog.setTabVisible(Tab::Agents, false);
        TEST_ASSERT(!dialog.isTabVisible(Tab::Agents));
        TEST_ASSERT(dialog.isTabVisible(Tab::Statistics));
        TEST_ASSERT(dialog.isTabVisible(Tab::Scripts));

        // Cancel drops the pending switches, Apply writes them.
        auto* enabled = dialog.scriptsWidget()->findChild<QCheckBox*>("scripthost_scriptsEnabled");
        enabled->click();
        dialog.reject();
        TEST_ASSERT(scripting.isEnabled());
        TEST_ASSERT(enabled->isChecked());
        enabled->click();
        dialog.findChild<QPushButton*>("qtllm_applyButton")->click();
        TEST_ASSERT(!scripting.isEnabled());
    }

    // #30: swapping the engine keeps the Scripts tab current.
    TEST_FUNCTION(testSettingsDialogTabSurvivesEngineSwap)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://127.0.0.1:9");
        QtLLM::SettingsDialog dialog;
        auto* tabs = dialog.findChild<QTabWidget*>("qtllm_settingsTabs");
        QWidget* scriptsPage = dialog.scriptsWidget();

        // Unbind, then bind a new engine.
        QtLLM::Scripting first(&client);
        dialog.setScripting(&first);
        tabs->setCurrentWidget(scriptsPage);
        dialog.setScripting(nullptr);
        TEST_ASSERT(tabs->currentWidget() != scriptsPage);
        QtLLM::Scripting second(&client);
        dialog.setScripting(&second);
        TEST_ASSERT(tabs->currentWidget() == scriptsPage);

        // The engine is destroyed, then a new one is bound.
        {
            QtLLM::Scripting third(&client);
            dialog.setScripting(&third);
            TEST_ASSERT(tabs->currentWidget() == scriptsPage);
        }
        TEST_ASSERT(!dialog.isTabVisible(QtLLM::SettingsDialog::Tab::Scripts));
        dialog.setScripting(&second);
        TEST_ASSERT(tabs->currentWidget() == scriptsPage);

        // The user picked another tab meanwhile: theirs wins.
        dialog.setScripting(nullptr);
        tabs->setCurrentWidget(dialog.toolSettingsWidget());
        dialog.setScripting(&first);
        TEST_ASSERT(tabs->currentWidget() == dialog.toolSettingsWidget());

        // Hidden by the application: no return to it.
        tabs->setCurrentWidget(scriptsPage);
        dialog.setTabVisible(QtLLM::SettingsDialog::Tab::Scripts, false);
        dialog.setTabVisible(QtLLM::SettingsDialog::Tab::Scripts, true);
        TEST_ASSERT(tabs->currentWidget() != scriptsPage);
    }
};

TEST_INSTANTIATE(TST_ScriptsWidget);
