#include <QApplication>
#include <QMessageBox>
#include "QtLLM.h"
#include "ChatWindow.h"

#define DEMO_ANTHROPIC_FOUNDRY 1
#define DEMO_OLLAMA 2

#define USED_DEMO DEMO_ANTHROPIC_FOUNDRY

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    // QSettings scope for persisted user settings.
    QCoreApplication::setOrganizationName("QtLLM");
    QCoreApplication::setApplicationName("LibraryExample");
	QtLLM::Profiler::start();
    Log::UI::createConsoleView(Log::UI::ConsoleViewType::nativeConsoleView);

#if USED_DEMO == DEMO_ANTHROPIC_FOUNDRY
    QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
    QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));

    // Optional: without them Foundry is not offered at start, and the window
    // starts on the provider last chosen in Settings (first start: the
    // claude.ai subscription through the Claude Code CLI).
    // ANTHROPIC_FOUNDRY_BASE_URL is a base URL — append the messages endpoint path
    const QString endpoint = (apiKey.isEmpty() || baseUrl.isEmpty()) ? QString() : baseUrl + "/v1/messages";
    ChatWindow window(apiKey, endpoint, "claude-sonnet-5-5");
#elif USED_DEMO == DEMO_OLLAMA
    ChatWindow window(QtLLM::Provider::Ollama, "", "http://localhost:11434/api/chat", "gpt-oss:20b");
#endif
    window.show();

    int ret = app.exec();
    QtLLM::Profiler::stop("LibraryExample.prof");
    return ret;
}
