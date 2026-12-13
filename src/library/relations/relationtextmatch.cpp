#include "library/relations/relationtextmatch.h"

#include <QChar>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <utility>

namespace relationtextmatch {

namespace {

// How alike two titles or albums must be to be the same: at least
// kMinSharedTokens words in common, at most kMaxExtraTokens words that the other
// value does not have and a token set ratio of at least kMinScore.
constexpr int kMinSharedTokens = 2;
constexpr int kMaxExtraTokens = 3;
constexpr double kMinScore = 90.0;
// Words that occur in more values than this (within the same scope) are too
// common to find values to compare with
constexpr int kMaxBucketSize = 150;

// Separates the scope (the artist) from the value in a key
const QChar kScopeSeparator = QChar(0x1F);

// Other names of an artist (cleaned): they give the cleaned main name. Add
// more aliases here.
const QHash<QString, QString>& artistAliases() {
    static const QHash<QString, QString> kAliases = {
            {QStringLiteral("tafkap"), QStringLiteral("prince")},
            {QStringLiteral("artist formerly known as prince"), QStringLiteral("prince")},
    };
    return kAliases;
}

// Names that are no artist: they never get a group
bool isIgnoredArtist(const QString& name) {
    static const QSet<QString> kIgnored = {
            QStringLiteral("various artists"),
            QStringLiteral("various"),
            QStringLiteral("va"),
            QStringLiteral("unknown artist"),
            QStringLiteral("unknown"),
            QStringLiteral("no artist"),
            QStringLiteral("****************************************"),
            QStringLiteral("++++++++++++++++++++++++++++++++++++++++"),
            QStringLiteral("----------------------------------------")};
    return kIgnored.contains(name);
}

QStringList tokensOf(const QString& text) {
    return text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

// Removes (text), [text] and {text}
QString stripBrackets(const QString& text) {
    static const QRegularExpression kBrackets(
            QStringLiteral("\\([^()]*\\)|\\[[^\\[\\]]*\\]|\\{[^{}]*\\}"));
    QString result = text;
    // Repeat for nested brackets
    for (int i = 0; i < 3; ++i) {
        QString stripped = result;
        stripped.remove(kBrackets);
        if (stripped == result) {
            break;
        }
        result = stripped;
    }
    return result;
}

// Removes version info after a hyphen: "Song - 7 Inch Version", "Song - Radio
// Edit", "Song - 2020 Remaster". The hyphen must have spaces around it and the
// text after it must contain a word that tells which version it is.
QString stripMetadataSuffix(const QString& text) {
    static const QRegularExpression kSeparator(
            QStringLiteral("\\s[-\\x{2013}\\x{2014}]\\s"));
    static const QRegularExpression kMetadata(
            QStringLiteral("\\b(remaster(ed)?|remix(ed)?|mix|version|edit|mono|"
                           "stereo|live|radio|extended|instrumental|acoustic|demo|"
                           "bonus|deluxe|edition|expanded|anniversary|single|album|"
                           "inch|vinyl|rm|feat|ft|featuring|\\d{4})\\b"),
            QRegularExpression::CaseInsensitiveOption);
    QString result = text;
    for (;;) {
        const qsizetype position = result.lastIndexOf(kSeparator);
        if (position < 0) {
            break;
        }
        const QString tail = result.mid(position + 3);
        if (!kMetadata.match(tail).hasMatch()) {
            break;
        }
        result = result.left(position);
    }
    return result;
}

// Lowercase, without accents, apostrophes removed (don't = dont), other
// punctuation as a space, "&" and "+" as "and", single spaces
QString plainText(const QString& text) {
    const QString decomposed = text.normalized(QString::NormalizationForm_D);
    QString result;
    result.reserve(decomposed.size());
    for (const QChar character : decomposed) {
        if (character.category() == QChar::Mark_NonSpacing) {
            continue; // accents
        }
        if (character.isLetterOrNumber()) {
            result += character.toCaseFolded();
        } else if (character == QLatin1Char('\'') || character == QChar(0x2019) ||
                character == QLatin1Char('`') || character == QChar(0x00B4)) {
            continue;
        } else if (character == QLatin1Char('&') || character == QLatin1Char('+')) {
            result += QStringLiteral(" and ");
        } else {
            result += QLatin1Char(' ');
        }
    }
    return result.simplified();
}

QStringList stripLeadingArticle(QStringList tokens) {
    static const QSet<QString> kArticles = {QStringLiteral("the"),
            QStringLiteral("a"),
            QStringLiteral("an"),
            QStringLiteral("le"),
            QStringLiteral("la"),
            QStringLiteral("les"),
            QStringLiteral("de"),
            QStringLiteral("het"),
            QStringLiteral("een")};
    if (tokens.size() > 1 && kArticles.contains(tokens.first())) {
        tokens.removeFirst();
    }
    return tokens;
}

// A volume or part number: another release or version, not the same one
bool isVolumeToken(const QString& token) {
    static const QSet<QString> kRoman = {QStringLiteral("i"),
            QStringLiteral("ii"),
            QStringLiteral("iii"),
            QStringLiteral("iv"),
            QStringLiteral("v"),
            QStringLiteral("vi"),
            QStringLiteral("vii"),
            QStringLiteral("viii"),
            QStringLiteral("ix"),
            QStringLiteral("x")};
    if (kRoman.contains(token)) {
        return true;
    }
    if (token.isEmpty() || token.size() > 2) {
        return false;
    }
    for (const QChar character : token) {
        if (!character.isDigit()) {
            return false;
        }
    }
    return true;
}

QString cleanText(Kind kind, const QString& value) {
    QString text = stripBrackets(value);
    if (kind == Kind::Title || kind == Kind::Album) {
        text = stripMetadataSuffix(text);
    }
    QStringList tokens = tokensOf(plainText(text));
    if (tokens.isEmpty()) {
        // Everything was in brackets: use the text with the brackets
        tokens = tokensOf(plainText(value));
    }
    if (kind == Kind::Title || kind == Kind::Album) {
        // Words that only tell which release it is (not in brackets)
        static const QSet<QString> kNoise = {QStringLiteral("remaster"),
                QStringLiteral("remastered"),
                QStringLiteral("remasters"),
                QStringLiteral("deluxe"),
                QStringLiteral("edition"),
                QStringLiteral("expanded"),
                QStringLiteral("anniversary"),
                QStringLiteral("mono"),
                QStringLiteral("stereo"),
                QStringLiteral("bonus")};
        QStringList meaningful;
        for (const QString& token : std::as_const(tokens)) {
            if (!kNoise.contains(token)) {
                meaningful.append(token);
            }
        }
        if (!meaningful.isEmpty()) {
            tokens = meaningful;
        }
    }
    tokens = stripLeadingArticle(tokens);
    QString cleaned = tokens.join(QLatin1Char(' '));
    if (kind == Kind::Artist) {
        cleaned = artistAliases().value(cleaned, cleaned);
    }
    return cleaned;
}

// "Mozart, W.A." and "W.A. Mozart" give the same result: "w a mozart"
QString cleanPerson(const QString& value) {
    QString text = stripBrackets(value).trimmed();
    const QStringList commaParts = text.split(QLatin1Char(','));
    if (commaParts.size() == 2 && !commaParts.at(0).trimmed().isEmpty() &&
            !commaParts.at(1).trimmed().isEmpty()) {
        // "Last, First" becomes "First Last"
        text = commaParts.at(1).trimmed() + QLatin1Char(' ') + commaParts.at(0).trimmed();
    }
    // Initials written together (WA, JS) become separate letters, but not in a
    // name that is written completely in capitals
    if (text != text.toUpper()) {
        static const QRegularExpression kInitials(
                QStringLiteral("\\b([A-Z])([A-Z])([A-Z])?\\b"));
        text.replace(kInitials, QStringLiteral("\\1 \\2 \\3"));
    }
    return tokensOf(plainText(text)).join(QLatin1Char(' '));
}

int levenshtein(const QString& a, const QString& b) {
    if (a == b) {
        return 0;
    }
    if (a.isEmpty()) {
        return static_cast<int>(b.size());
    }
    if (b.isEmpty()) {
        return static_cast<int>(a.size());
    }
    QList<int> previous(b.size() + 1);
    QList<int> current(b.size() + 1);
    for (int j = 0; j <= b.size(); ++j) {
        previous[j] = j;
    }
    for (int i = 1; i <= a.size(); ++i) {
        current[0] = i;
        for (int j = 1; j <= b.size(); ++j) {
            const int cost = a.at(i - 1) == b.at(j - 1) ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost});
        }
        std::swap(previous, current);
    }
    return previous[b.size()];
}

// 0-100: how much the strings look alike
double similarity(const QString& a, const QString& b) {
    const int longest = static_cast<int>(std::max(a.size(), b.size()));
    if (longest == 0) {
        return 100.0;
    }
    return 100.0 * (1.0 - static_cast<double>(levenshtein(a, b)) / longest);
}

struct TokenSet {
    QStringList shared;
    QStringList onlyA;
    QStringList onlyB;
    double score = 0.0;
};

TokenSet compareTokens(const QStringList& tokensA, const QStringList& tokensB) {
    const QSet<QString> setA(tokensA.begin(), tokensA.end());
    const QSet<QString> setB(tokensB.begin(), tokensB.end());
    TokenSet result;
    for (const QString& token : setA) {
        if (setB.contains(token)) {
            result.shared.append(token);
        } else {
            result.onlyA.append(token);
        }
    }
    for (const QString& token : setB) {
        if (!setA.contains(token)) {
            result.onlyB.append(token);
        }
    }
    result.shared.sort();
    result.onlyA.sort();
    result.onlyB.sort();

    const QString sortedShared = result.shared.join(QLatin1Char(' '));
    const QString combinedA = (result.shared + result.onlyA).join(QLatin1Char(' '));
    const QString combinedB = (result.shared + result.onlyB).join(QLatin1Char(' '));
    result.score = std::max({similarity(sortedShared, combinedA),
            similarity(sortedShared, combinedB),
            similarity(combinedA, combinedB)});
    return result;
}

// Are two titles or albums (cleaned, with the same scope) the same?
bool textValuesMatch(const QStringList& tokensA, const QStringList& tokensB) {
    const TokenSet comparison = compareTokens(tokensA, tokensB);
    if (comparison.shared.size() < kMinSharedTokens) {
        return false;
    }
    if (std::max(comparison.onlyA.size(), comparison.onlyB.size()) > kMaxExtraTokens) {
        return false;
    }
    // A different volume or part number is another release or version
    const QStringList differing = comparison.onlyA + comparison.onlyB;
    for (const QString& token : differing) {
        if (isVolumeToken(token)) {
            return false;
        }
    }
    return comparison.score >= kMinScore;
}

QHash<QString, QString> clusterText(const QHash<QString, int>& countByValue) {
    struct Entry {
        QString value;
        QString scope;
        QStringList tokens;
        int count;
    };
    QList<Entry> entries;
    entries.reserve(countByValue.size());
    // The values that have a word, per scope: only these are compared
    QHash<QString, QList<int>> buckets;
    for (auto it = countByValue.constBegin(); it != countByValue.constEnd(); ++it) {
        Entry entry;
        entry.value = it.key();
        const qsizetype separator = it.key().indexOf(kScopeSeparator);
        entry.scope = separator < 0 ? QString() : it.key().left(separator);
        entry.tokens = tokensOf(separator < 0 ? it.key() : it.key().mid(separator + 1));
        entry.count = it.value();
        const int entryIndex = static_cast<int>(entries.size());
        for (const QString& token : std::as_const(entry.tokens)) {
            buckets[entry.scope + kScopeSeparator + token].append(entryIndex);
        }
        entries.append(entry);
    }

    QList<int> parent(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        parent[i] = i;
    }
    const auto find = [&parent](int index) {
        while (parent[index] != index) {
            parent[index] = parent[parent[index]];
            index = parent[index];
        }
        return index;
    };

    // Compare every value with the values that have its rarest words
    QSet<qint64> compared;
    QList<std::pair<int, QString>> rarest;
    for (int i = 0; i < entries.size(); ++i) {
        const Entry& entry = entries.at(i);
        if (entry.tokens.size() < kMinSharedTokens) {
            continue;
        }
        rarest.clear();
        for (const QString& token : std::as_const(entry.tokens)) {
            const QString bucketKey = entry.scope + kScopeSeparator + token;
            rarest.append({static_cast<int>(buckets.value(bucketKey).size()), bucketKey});
        }
        std::sort(rarest.begin(), rarest.end());
        const int limit = std::min(2, static_cast<int>(rarest.size()));
        for (int r = 0; r < limit; ++r) {
            if (rarest.at(r).first > kMaxBucketSize) {
                continue;
            }
            const QList<int> bucket = buckets.value(rarest.at(r).second);
            for (const int other : bucket) {
                if (other == i) {
                    continue;
                }
                const qint64 pairKey = static_cast<qint64>(std::min(i, other)) * entries.size() +
                        std::max(i, other);
                if (compared.contains(pairKey)) {
                    continue;
                }
                compared.insert(pairKey);
                if (textValuesMatch(entry.tokens, entries.at(other).tokens)) {
                    parent[find(i)] = find(other);
                }
            }
        }
    }

    // The representative of a group is its most frequent value
    const auto isBetter = [](const Entry& candidate, const Entry& current) {
        if (candidate.count != current.count) {
            return candidate.count > current.count;
        }
        if (candidate.value.size() != current.value.size()) {
            return candidate.value.size() < current.value.size();
        }
        return candidate.value < current.value;
    };
    QHash<int, int> bestOfRoot;
    for (int i = 0; i < entries.size(); ++i) {
        const int root = find(i);
        const auto best = bestOfRoot.constFind(root);
        if (best == bestOfRoot.constEnd() || isBetter(entries.at(i), entries.at(best.value()))) {
            bestOfRoot.insert(root, i);
        }
    }
    QHash<QString, QString> representativeOf;
    for (int i = 0; i < entries.size(); ++i) {
        representativeOf.insert(entries.at(i).value, entries.at(bestOfRoot.value(find(i))).value);
    }
    return representativeOf;
}

bool initialMatches(const QString& a, const QString& b) {
    return a == b || (a.size() == 1 && b.startsWith(a)) || (b.size() == 1 && a.startsWith(b));
}

// Are two cleaned persons the same? The surnames are the same, the first names
// match (w = wolfgang). A surname alone matches every first name.
bool personsCompatible(const QString& a, const QString& b) {
    QStringList givenA = tokensOf(a);
    QStringList givenB = tokensOf(b);
    if (givenA.isEmpty() || givenB.isEmpty()) {
        return false;
    }
    givenA.removeLast();
    givenB.removeLast();
    if (givenA.isEmpty() || givenB.isEmpty()) {
        return true;
    }
    const QStringList& shorter = givenA.size() <= givenB.size() ? givenA : givenB;
    const QStringList& longer = givenA.size() <= givenB.size() ? givenB : givenA;
    for (const QString& token : shorter) {
        bool found = false;
        for (const QString& other : longer) {
            if (initialMatches(token, other)) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

QHash<QString, QString> clusterPersons(const QHash<QString, int>& countByValue) {
    QHash<QString, QStringList> valuesBySurname;
    for (auto it = countByValue.constBegin(); it != countByValue.constEnd(); ++it) {
        const QStringList tokens = tokensOf(it.key());
        if (!tokens.isEmpty()) {
            valuesBySurname[tokens.last()].append(it.key());
        }
    }

    QHash<QString, QString> representativeOf;
    QStringList representatives;
    for (auto bucket = valuesBySurname.begin(); bucket != valuesBySurname.end(); ++bucket) {
        QStringList& values = bucket.value();
        // Full names first (the most frequent first), a surname alone last: it
        // joins the biggest group and does not make groups join each other
        std::sort(values.begin(),
                values.end(),
                [&countByValue](const QString& a, const QString& b) {
                    const bool aHasGivenNames = a.contains(QLatin1Char(' '));
                    const bool bHasGivenNames = b.contains(QLatin1Char(' '));
                    if (aHasGivenNames != bHasGivenNames) {
                        return aHasGivenNames;
                    }
                    const int countA = countByValue.value(a);
                    const int countB = countByValue.value(b);
                    if (countA != countB) {
                        return countA > countB;
                    }
                    if (a.size() != b.size()) {
                        return a.size() > b.size();
                    }
                    return a < b;
                });
        representatives.clear();
        for (const QString& value : std::as_const(values)) {
            bool joined = false;
            for (const QString& representative : std::as_const(representatives)) {
                if (personsCompatible(value, representative)) {
                    representativeOf.insert(value, representative);
                    joined = true;
                    break;
                }
            }
            if (!joined) {
                representatives.append(value);
                representativeOf.insert(value, value);
            }
        }
    }
    return representativeOf;
}

} // namespace

QString clean(Kind kind, const QString& value) {
    return kind == Kind::Composer ? cleanPerson(value) : cleanText(kind, value);
}

QStringList splitCredit(const QString& credit) {
    static const QRegularExpression kSeparator(
            QStringLiteral("\\s*(?:&|\\+|,|;|/"
                           "|\\s(?:and|feat\\.?|featuring|ft\\.?|with|vs\\.?|x)"
                           "\\s)\\s*"),
            QRegularExpression::CaseInsensitiveOption);
    QStringList parts;
    const QStringList rawParts = stripBrackets(credit).split(kSeparator);
    for (const QString& part : rawParts) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            parts.append(trimmed);
        }
    }
    return parts;
}

QString primaryArtist(const QString& credit) {
    const QStringList parts = splitCredit(credit);
    return parts.isEmpty() ? QString() : clean(Kind::Artist, parts.first());
}

QString withScope(const QString& scopeCredit, const QString& cleanedValue) {
    return primaryArtist(scopeCredit) + kScopeSeparator + cleanedValue;
}

double tokenSetRatio(const QString& a, const QString& b, int* sharedTokens, int* extraTokens) {
    const TokenSet comparison = compareTokens(tokensOf(a), tokensOf(b));
    if (sharedTokens) {
        *sharedTokens = static_cast<int>(comparison.shared.size());
    }
    if (extraTokens) {
        *extraTokens = static_cast<int>(
                std::max(comparison.onlyA.size(), comparison.onlyB.size()));
    }
    return comparison.score;
}

QHash<QString, QString> clusterValues(Kind kind, const QHash<QString, int>& countByValue) {
    switch (kind) {
    case Kind::Title:
    case Kind::Album:
        return clusterText(countByValue);
    case Kind::Composer:
        return clusterPersons(countByValue);
    case Kind::Artist:
        break;
    }
    QHash<QString, QString> identity;
    for (auto it = countByValue.constBegin(); it != countByValue.constEnd(); ++it) {
        identity.insert(it.key(), it.key());
    }
    return identity;
}

ArtistResolver::ArtistResolver(const QHash<QString, int>& countByCredit) {
    // The names that occur alone as the artist of a track
    QSet<QString> standalone;
    for (auto it = countByCredit.constBegin(); it != countByCredit.constEnd(); ++it) {
        const QStringList parts = splitCredit(it.key());
        if (parts.size() == 1) {
            const QString name = clean(Kind::Artist, parts.first());
            if (!name.isEmpty()) {
                standalone.insert(name);
            }
        }
    }

    QStringList usable;
    QStringList known;
    for (auto it = countByCredit.constBegin(); it != countByCredit.constEnd(); ++it) {
        const QString& credit = it.key();
        const QStringList parts = splitCredit(credit);
        QStringList names;
        for (const QString& part : parts) {
            const QString name = clean(Kind::Artist, part);
            if (!name.isEmpty()) {
                names.append(name);
            }
        }

        QStringList entities;
        // true: the credit is the way this artist is written, it counts for how
        // the artist is displayed
        bool votes = false;
        if (names.size() == 1) {
            entities = names;
            votes = true;
        } else if (names.size() > 1) {
            known.clear();
            for (const QString& name : std::as_const(names)) {
                if (standalone.contains(name) && !known.contains(name)) {
                    known.append(name);
                }
            }
            const bool firstIsKnown = standalone.contains(names.first());
            if (known.size() >= 2 || (known.size() == 1 && firstIsKnown)) {
                entities = known;
            } else {
                // Not a collaboration of known artists (Simon & Garfunkel)
                entities = QStringList{clean(Kind::Artist, credit)};
                votes = true;
            }
        }

        usable.clear();
        for (const QString& entity : std::as_const(entities)) {
            if (!entity.isEmpty() && !isIgnoredArtist(entity)) {
                usable.append(entity);
            }
        }
        m_entitiesByCredit.insert(credit, usable);
        if (votes && usable.size() == 1) {
            m_votesByEntity[usable.first()][credit] += it.value();
        }
    }
}

QStringList ArtistResolver::entities(const QString& credit) const {
    return m_entitiesByCredit.value(credit);
}

QString ArtistResolver::displayName(const QString& entity) const {
    const QHash<QString, int> votes = m_votesByEntity.value(entity);
    QString best;
    int bestCount = 0;
    for (auto it = votes.constBegin(); it != votes.constEnd(); ++it) {
        const bool better = it.value() > bestCount ||
                (it.value() == bestCount && it.key().size() < best.size()) ||
                (it.value() == bestCount && it.key().size() == best.size() && it.key() < best);
        if (better) {
            best = it.key();
            bestCount = it.value();
        }
    }
    return best.isEmpty() ? entity : best.trimmed();
}

} // namespace relationtextmatch
