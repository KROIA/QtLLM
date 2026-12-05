#pragma once
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

// Internal: the keyword matching behind find_tools and app_help_search.
// Not part of the public API.
//
// ponytail: stems, filler words and a small synonym list; hit@3 for
// paraphrased queries is measured in TST_ToolSearch (QL-25): find_tools 12/13 (92%) paraphrased, 9/12 (75%) held out (38% before); app_help_search 6/6. An
// embedding index (e.g. Ollama /api/embed, cached in dataDirectory()) is the
// upgrade if real queries keep missing.
namespace QtLLM
{
    namespace KeywordSearch
    {
        // Word forms meet: "removes", "removing", "removed" -> "remov". The stem
        // keeps at least 4 letters, so "note" stays apart from "not".
        inline QString stem(const QString& word)
        {
            // Short words meet their plural and "-ing"/"-ed" form on a 3 letter
            // stem: "boxes" -> "box", "uses"/"using"/"used" -> "use". Only "-xes", as
            // "cases"/"sizes" belong to "case"/"size". Not "this", "plus", "class",
            // "news" or German "dies"/"eins"; "-ing"/"-ed" only after a vowel, so "thing" is
            // not "the" and "need" is not "nee".
            const int n = word.size();
            if (n == 5 && word.endsWith(QLatin1String("es")) && word.at(2) == QLatin1Char('x'))
                return word.left(3);
            if (n == 4 && word.endsWith(QLatin1Char('s')) && !word.endsWith(QLatin1String("ss"))
                && !word.endsWith(QLatin1String("us")) && !word.endsWith(QLatin1String("is"))
                && word != QLatin1String("news") && word != QLatin1String("dies") && word != QLatin1String("eins"))
                return word.left(3);
            if (((n == 5 && word.endsWith(QLatin1String("ing"))) || (n == 4 && word.endsWith(QLatin1String("ed"))))
                && QStringLiteral("aeiou").contains(word.at(0)))
                return word.left(2) + QLatin1Char('e');

            static const QLatin1String suffixes[] = {QLatin1String("ies"), QLatin1String("ing"),
                                                     QLatin1String("ed"), QLatin1String("es"),
                                                     QLatin1String("s"), QLatin1String("e")};
            for (const QLatin1String& suffix : suffixes) {
                if (word.size() - suffix.size() >= 4 && word.endsWith(suffix))
                    return word.left(word.size() - suffix.size())
                         + (suffix == QLatin1String("ies") ? QStringLiteral("y") : QString());
            }
            return word;
        }

        struct Word
        {
            QString stem;
            int     position;   // in the text the word was taken from
        };

        // Lower-case word stems of a text, letters of any script; '_' separates
        // too, so tool names split.
        inline QList<Word> words(const QString& text)
        {
            static const QRegularExpression word(QStringLiteral("[^\\W_]+"),
                                                 QRegularExpression::UseUnicodePropertiesOption);
            QList<Word> result;
            QRegularExpressionMatchIterator it = word.globalMatch(text);
            while (it.hasNext()) {
                const QRegularExpressionMatch match = it.next();
                result.append({stem(match.captured().toLower()), int(match.capturedStart())});
            }
            return result;
        }

        inline QStringList stems(const QString& text)
        {
            QStringList result;
            for (const Word& word : words(text))
                result.append(word.stem);
            return result;
        }

        // The query's words without filler, each with the stems of its synonyms.
        // A query of filler only keeps its words rather than becoming empty.
        inline QList<QStringList> query(const QString& text)
        {
            static const QSet<QString> filler = []() {
                QSet<QString> set;
                for (const QString& word : stems(QStringLiteral(
                         "the and for are was you your how what which does did have has can could "
                         "some with this that from into onto out about any all its it is am my me "
                         "our there then than a an i to of in on at do be so or as by if")))
                    set.insert(word);
                return set;
            }();
            // Words users and models have for the same thing in an application.
            static const QList<QStringList> synonyms = []() {
                QList<QStringList> groups;
                for (const char* group : {"delete remove erase discard", "add insert",
                                          "picture image photo", "chart graph diagram plot",
                                          "color colour", "url link website webpage browser",
                                          "stop cancel abort halt terminate", "font typeface",
                                          "open load", "save store", "show display",
                                          "find search locate", "copy clipboard", "undo revert",
                                          "print printer", "backup recovery restore crash",
                                          "license serial activation", "share colleague coworker",
                                          "choose pick select", "mail email"})
                    groups.append(stems(QString::fromLatin1(group)));
                return groups;
            }();

            QList<QStringList> result, all;
            for (const Word& word : words(text)) {
                QStringList alternatives{word.stem};
                for (const QStringList& group : synonyms) {
                    if (group.contains(word.stem)) {
                        alternatives = group;
                        break;
                    }
                }
                all.append(alternatives);
                if (!filler.contains(word.stem))
                    result.append(alternatives);
            }
            return result.isEmpty() ? all : result;
        }

        // Position of the first word of `text` that is one of the alternatives,
        // or starts with one of 5 letters or more ("remov" finds "removal"); -1 if none.
        inline int indexOf(const QList<Word>& text, const QStringList& alternatives)
        {
            for (const Word& word : text) {
                for (const QString& alternative : alternatives) {
                    if (word.stem == alternative || (alternative.size() >= 5 && word.stem.startsWith(alternative)))
                        return word.position;
                }
            }
            return -1;
        }
    }
}
