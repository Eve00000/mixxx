#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

// Functions to compare names, titles and albums that are written in different
// ways ("A Night at the Opera" = "A Night At The Opera (Remaster)"). They are
// used by the automatic relation generator.
namespace relationtextmatch {

enum class Kind {
    Title,
    Album,
    Artist,
    Composer,
};

// The value in the form in which it is compared: lowercase, no accents or
// punctuation, "&" as "and", without bracketed text, without version info after
// a hyphen ("- 7 Inch Version"), without a leading article ("The", "A", ...).
// For artists the aliases are applied, for composers "Mozart, W.A." and
// "W.A. Mozart" give the same result.
QString clean(Kind kind, const QString& value);

// The artists of an artist credit: "Prince & The Revolution" gives "Prince" and
// "The Revolution". Separators: & and + , ; / feat. featuring ft. with vs. x
QStringList splitCredit(const QString& credit);

// The cleaned name of the first artist of a credit (empty without credit)
QString primaryArtist(const QString& credit);

// The cleaned value with the primary artist of the credit in front of it: values
// only match with each other when they have the same artist
QString withScope(const QString& scopeCredit, const QString& cleanedValue);

// Token set ratio (0-100) of two cleaned values: the words they share are
// compared with the words that are not shared, so the order of the words does
// not matter and a value with extra words still matches. sharedTokens and
// extraTokens (the most words one of the values has that the other does not
// have) are optional outputs.
double tokenSetRatio(const QString& a,
        const QString& b,
        int* sharedTokens = nullptr,
        int* extraTokens = nullptr);

// Joins the cleaned values that mean the same: returns the representative of
// the group for every value. countByValue holds how often a value occurs, the
// most frequent value of a group is its representative. Titles and albums are
// compared with the token set ratio (values with a scope are only compared
// within the same scope), composers by surname and initials.
QHash<QString, QString> clusterValues(Kind kind, const QHash<QString, int>& countByValue);

// Finds the artists in artist credits. An artist is only split off a
// collaboration when that name also occurs alone as the artist of a track, so
// "Prince & The Revolution" belongs to Prince but "Simon & Garfunkel" stays
// together.
class ArtistResolver {
  public:
    // countByCredit: the artist credits of all tracks, and how often they occur
    explicit ArtistResolver(const QHash<QString, int>& countByCredit);

    // The artists (cleaned names) of a credit, a track belongs to the group of
    // every artist in its credit
    QStringList entities(const QString& credit) const;

    // The name of an artist as it is mostly written
    QString displayName(const QString& entity) const;

  private:
    QHash<QString, QStringList> m_entitiesByCredit;
    QHash<QString, QHash<QString, int>> m_votesByEntity;
};

} // namespace relationtextmatch
