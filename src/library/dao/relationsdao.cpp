#include "library/dao/relationsdao.h"

#include <QSqlQuery>
#include <QtDebug>

#include "library/dao/trackschema.h"
#include "library/queryutil.h"
#include "util/assert.h"
#include "util/db/fwdsqlquery.h"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger = mixxx::Logger("RelationsDAO");

RelationsDao::Relation relationFromRow(const QSqlRecord& row) {
    return RelationsDao::Relation{
            DbId(row.value(row.indexOf("id"))),
            row.value(row.indexOf("rel_type")).toString(),
            row.value(row.indexOf("rel_description")).toString(),
            row.value(row.indexOf("rel_datetime_added")).toDateTime(),
    };
}

RelationsDao::RelationGroup relationGroupFromRow(const QSqlRecord& row) {
    return RelationsDao::RelationGroup{
            DbId(row.value(row.indexOf("id"))),
            DbId(row.value(row.indexOf("rg_rel_id"))),
            row.value(row.indexOf("rg_comment")).toString(),
            row.value(row.indexOf("rg_datetime_added")).toDateTime(),
    };
}

} // namespace

QList<RelationsDao::Relation> RelationsDao::allRelations() const {
    QList<Relation> relations;
    if (!m_database.isOpen()) {
        return relations;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral("SELECT * FROM " RELATIONS_TABLE
                           " ORDER BY rel_type COLLATE NOCASE, rel_type "));
    DEBUG_ASSERT(query.isPrepared() && !query.hasError());

    if (!query.execPrepared()) {
        kLogger.warning() << "Failed to load relations";
        DEBUG_ASSERT(!"failed query");
        return relations;
    }
    while (query.next()) {
        relations.append(relationFromRow(query.record()));
    }
    return relations;
}

RelationsDao::Relation RelationsDao::relationById(DbId id) const {
    if (!m_database.isOpen() || !id.isValid()) {
        return Relation{};
    }

    FwdSqlQuery query(m_database,
            QStringLiteral("SELECT * FROM " RELATIONS_TABLE " WHERE id=:id"));
    DEBUG_ASSERT(query.isPrepared() && !query.hasError());
    query.bindValue(":id", id.toVariant());

    if (!query.execPrepared() || !query.next()) {
        return Relation{};
    }
    return relationFromRow(query.record());
}

DbId RelationsDao::addRelation(const QString& type, const QString& description) const {
    DEBUG_ASSERT(!type.isEmpty());
    if (!m_database.isOpen()) {
        return DbId();
    }

    // Defensive check (no UNIQUE index in schema rev 41)
    {
        FwdSqlQuery exists(m_database,
                QStringLiteral("SELECT id FROM " RELATIONS_TABLE
                               // " WHERE rel_type=:type"));
                               " WHERE rel_type=:type COLLATE NOCASE"));
        DEBUG_ASSERT(exists.isPrepared() && !exists.hasError());
        exists.bindValue(":type", type);
        if (exists.execPrepared() && exists.next()) {
            return DbId(exists.record().value(exists.record().indexOf("id")));
        }
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
            "INSERT INTO " RELATIONS_TABLE
            " (rel_type, rel_description, rel_datetime_added) "
            "VALUES (:type, :description, :datetime_added)"));
    query.bindValue(":type", type);
    query.bindValue(":description", description);
    query.bindValue(":datetime_added", QDateTime::currentDateTimeUtc());

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return DbId();
    }
    const DbId newId(query.lastInsertId());
    DEBUG_ASSERT(newId.isValid());
    return newId;
}

bool RelationsDao::removeRelation(DbId id) const {
    if (!m_database.isOpen() || !id.isValid()) {
        return false;
    }

    {
        FwdSqlQuery check(m_database,
                QStringLiteral(
                        "SELECT COUNT(*) AS cnt FROM " RELATION_GROUPS_TABLE
                        " WHERE rg_rel_id=:id"));
        DEBUG_ASSERT(check.isPrepared() && !check.hasError());
        check.bindValue(":id", id.toVariant());
        if (check.execPrepared() && check.next()) {
            const QSqlRecord record = check.record();
            if (record.value(record.indexOf("cnt")).toInt() > 0) {
                kLogger.warning()
                        << "removeRelation: groups still reference relation"
                        << id.toString();
                return false;
            }
        }
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM " RELATIONS_TABLE " WHERE id=:id"));
    query.bindValue(":id", id.toVariant());

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}

int RelationsDao::groupCountForRelation(DbId id) const {
    if (!m_database.isOpen() || !id.isValid()) {
        return 0;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral("SELECT COUNT(*) AS cnt FROM " RELATION_GROUPS_TABLE
                           " WHERE rg_rel_id=:id"));
    DEBUG_ASSERT(query.isPrepared() && !query.hasError());
    query.bindValue(":id", id.toVariant());

    if (!query.execPrepared() || !query.next()) {
        return 0;
    }
    const QSqlRecord record = query.record();
    return record.value(record.indexOf("cnt")).toInt();
}

bool RelationsDao::updateRelation(DbId id,
        const QString& type,
        const QString& description) const {
    if (!m_database.isOpen() || !id.isValid() || type.isEmpty()) {
        return false;
    }

    // Another type with the same name (ignoring case) is not allowed
    {
        FwdSqlQuery exists(m_database,
                QStringLiteral("SELECT id FROM " RELATIONS_TABLE
                               " WHERE rel_type=:type COLLATE NOCASE AND id<>:id"));
        DEBUG_ASSERT(exists.isPrepared() && !exists.hasError());
        exists.bindValue(":type", type);
        exists.bindValue(":id", id.toVariant());
        if (exists.execPrepared() && exists.next()) {
            return false;
        }
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("UPDATE " RELATIONS_TABLE
                                 " SET rel_type=:type, rel_description=:description "
                                 "WHERE id=:id"));
    query.bindValue(":type", type);
    query.bindValue(":description", description);
    query.bindValue(":id", id.toVariant());

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}

bool RelationsDao::mergeRelations(DbId sourceId, DbId targetId) const {
    if (!m_database.isOpen() || !sourceId.isValid() || !targetId.isValid() ||
            sourceId == targetId) {
        return false;
    }

    ScopedTransaction transaction(m_database);

    QSqlQuery moveGroups(m_database);
    moveGroups.prepare(QStringLiteral("UPDATE " RELATION_GROUPS_TABLE
                                      " SET rg_rel_id=:target WHERE rg_rel_id=:source"));
    moveGroups.bindValue(":target", targetId.toVariant());
    moveGroups.bindValue(":source", sourceId.toVariant());
    if (!moveGroups.exec()) {
        LOG_FAILED_QUERY(moveGroups);
        return false;
    }

    QSqlQuery deleteSource(m_database);
    deleteSource.prepare(QStringLiteral("DELETE FROM " RELATIONS_TABLE " WHERE id=:source"));
    deleteSource.bindValue(":source", sourceId.toVariant());
    if (!deleteSource.exec()) {
        LOG_FAILED_QUERY(deleteSource);
        return false;
    }

    return transaction.commit();
}

bool RelationsDao::removeRelationWithGroups(DbId id) const {
    if (!m_database.isOpen() || !id.isValid()) {
        return false;
    }

    ScopedTransaction transaction(m_database);

    const QStringList statements = {
            QStringLiteral("DELETE FROM " RELATION_GROUP_TRACKS_TABLE
                           " WHERE rgt_group_id IN (SELECT id FROM " RELATION_GROUPS_TABLE
                           " WHERE rg_rel_id=:id)"),
            QStringLiteral("DELETE FROM " RELATION_GROUPS_TABLE " WHERE rg_rel_id=:id"),
            QStringLiteral("DELETE FROM " RELATIONS_TABLE " WHERE id=:id")};
    for (const QString& statement : statements) {
        QSqlQuery query(m_database);
        query.prepare(statement);
        query.bindValue(":id", id.toVariant());
        if (!query.exec()) {
            LOG_FAILED_QUERY(query);
            return false;
        }
    }

    return transaction.commit();
}

int RelationsDao::removeUnusedRelations() const {
    if (!m_database.isOpen()) {
        return 0;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM " RELATIONS_TABLE
                                 " WHERE NOT EXISTS (SELECT 1 FROM " RELATION_GROUPS_TABLE
                                 " WHERE rg_rel_id = " RELATIONS_TABLE ".id)"));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return 0;
    }
    return query.numRowsAffected();
}

DbId RelationsDao::createGroup(DbId relationId,
        const QList<TrackId>& tracks,
        const QString& comment) const {
    if (!m_database.isOpen() || tracks.size() < 2) {
        kLogger.warning() << "createGroup: need at least 2 tracks and an open DB";
        return DbId();
    }

    /*QList<TrackId> unique = tracks;
    std::sort(unique.begin(), unique.end());
    unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
    if (unique.size() < 2) {
        return DbId();
    }*/
    // Remove duplicates but keep the order chosen by the user: the order in
    // which the tracks are inserted is the order of the group
    QList<TrackId> unique;
    QSet<TrackId> seenTrackIds;
    for (const TrackId& trackId : tracks) {
        if (trackId.isValid() && !seenTrackIds.contains(trackId)) {
            seenTrackIds.insert(trackId);
            unique.append(trackId);
        }
    }
    if (unique.size() < 2) {
        return DbId();
    }

    QSqlQuery groupQuery(m_database);
    groupQuery.prepare(QStringLiteral(
            "INSERT INTO " RELATION_GROUPS_TABLE
            " (rg_rel_id, rg_comment, rg_datetime_added) "
            "VALUES (:rg_rel_id, :rg_comment, :rg_datetime_added)"));
    groupQuery.bindValue(":rg_rel_id", relationId.toVariant());
    groupQuery.bindValue(":rg_comment", comment);
    groupQuery.bindValue(":rg_datetime_added", QDateTime::currentDateTimeUtc());

    if (!groupQuery.exec()) {
        LOG_FAILED_QUERY(groupQuery);
        return DbId();
    }
    const DbId groupId(groupQuery.lastInsertId());
    DEBUG_ASSERT(groupId.isValid());

    QSqlQuery trackQuery(m_database);
    trackQuery.prepare(QStringLiteral(
            "INSERT INTO " RELATION_GROUP_TRACKS_TABLE
            " "
            "(rgt_group_id, rgt_track_id, rgt_comment, rgt_datetime_added) "
            "VALUES (:rgt_group_id, :rgt_track_id, :rgt_comment, :rgt_datetime_added)"));
    const QDateTime now = QDateTime::currentDateTimeUtc();

    for (TrackId trackId : unique) {
        trackQuery.bindValue(":rgt_group_id", groupId.toVariant());
        trackQuery.bindValue(":rgt_track_id", trackId.toVariant());
        trackQuery.bindValue(":rgt_comment", QVariant());
        trackQuery.bindValue(":rgt_datetime_added", now);

        if (!trackQuery.exec()) {
            LOG_FAILED_QUERY(trackQuery);
            removeGroup(groupId);
            return DbId();
        }
    }
    return groupId;
}

QList<RelationsDao::RelationGroup> RelationsDao::groupsForTrack(TrackId trackId) const {
    QList<RelationGroup> groups;
    if (!m_database.isOpen() || !trackId.isValid()) {
        return groups;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral("SELECT g.* FROM " RELATION_GROUPS_TABLE " g "
                           "JOIN " RELATION_GROUP_TRACKS_TABLE
                           " gt ON gt.rgt_group_id = g.id "
                           "WHERE gt.rgt_track_id=:track_id "
                           "ORDER BY g.id"));
    DEBUG_ASSERT(query.isPrepared() && !query.hasError());
    query.bindValue(":track_id", trackId.toVariant());

    if (!query.execPrepared()) {
        kLogger.warning() << "Failed to load groups for track" << trackId;
        return groups;
    }
    while (query.next()) {
        groups.append(relationGroupFromRow(query.record()));
    }
    return groups;
}

bool RelationsDao::removeGroup(DbId groupId) const {
    if (!m_database.isOpen() || !groupId.isValid()) {
        return false;
    }

    {
        QSqlQuery delTracks(m_database);
        delTracks.prepare(
                QStringLiteral("DELETE FROM " RELATION_GROUP_TRACKS_TABLE
                               " WHERE rgt_group_id=:id"));
        delTracks.bindValue(":id", groupId.toVariant());
        if (!delTracks.exec()) {
            LOG_FAILED_QUERY(delTracks);
            return false;
        }
        // qDebug() << "[RelationsDao] removeGroup" << groupId.toString()
        //         << "deleted track rows:" << delTracks.numRowsAffected();
    }

    QSqlQuery delGroup(m_database);
    delGroup.prepare(QStringLiteral("DELETE FROM " RELATION_GROUPS_TABLE " WHERE id=:id"));
    delGroup.bindValue(":id", groupId.toVariant());

    if (!delGroup.exec()) {
        LOG_FAILED_QUERY(delGroup);
        return false;
    }
    // qDebug() << "[RelationsDao] removeGroup" << groupId.toString()
    //         << "deleted group rows:" << delGroup.numRowsAffected();
    return true;
}

bool RelationsDao::updateGroupComment(DbId groupId, const QString& comment) const {
    if (!m_database.isOpen() || !groupId.isValid()) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("UPDATE " RELATION_GROUPS_TABLE
                                 " SET rg_comment=:comment WHERE id=:id"));
    query.bindValue(":comment", comment);
    query.bindValue(":id", groupId.toVariant());

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}

QList<TrackId> RelationsDao::tracksInGroup(DbId groupId) const {
    QList<TrackId> tracks;
    if (!m_database.isOpen() || !groupId.isValid()) {
        return tracks;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral(
                    "SELECT rgt_track_id FROM " RELATION_GROUP_TRACKS_TABLE " "
                    "WHERE rgt_group_id=:id ORDER BY id"));
    DEBUG_ASSERT(query.isPrepared() && !query.hasError());
    query.bindValue(":id", groupId.toVariant());

    if (!query.execPrepared()) {
        return tracks;
    }
    while (query.next()) {
        const QSqlRecord record = query.record();
        tracks.append(TrackId(record.value(record.indexOf("rgt_track_id"))));
    }
    return tracks;
}

QList<RelationsDao::GroupTrack> RelationsDao::groupTracks(DbId groupId) const {
    QList<GroupTrack> tracks;
    if (!m_database.isOpen() || !groupId.isValid()) {
        return tracks;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral(
                    "SELECT rgt_track_id, rgt_comment FROM " RELATION_GROUP_TRACKS_TABLE " "
                    "WHERE rgt_group_id=:id ORDER BY id"));
    DEBUG_ASSERT(query.isPrepared() && !query.hasError());
    query.bindValue(":id", groupId.toVariant());

    if (!query.execPrepared()) {
        return tracks;
    }
    while (query.next()) {
        const QSqlRecord record = query.record();
        tracks.append(GroupTrack{
                TrackId(record.value(record.indexOf("rgt_track_id"))),
                record.value(record.indexOf("rgt_comment")).toString()});
    }
    return tracks;
}

bool RelationsDao::setTrackComment(DbId groupId, TrackId trackId, const QString& comment) const {
    if (!m_database.isOpen() || !groupId.isValid() || !trackId.isValid()) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
            "UPDATE " RELATION_GROUP_TRACKS_TABLE
            " SET rgt_comment=:comment "
            "WHERE rgt_group_id=:group_id AND rgt_track_id=:track_id"));
    query.bindValue(":comment", comment);
    query.bindValue(":group_id", groupId.toVariant());
    query.bindValue(":track_id", trackId.toVariant());

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}

DbId RelationsDao::createGroupWithTrackComments(DbId relationId,
        const QList<GroupTrack>& tracks,
        const QString& comment) const {
    if (!m_database.isOpen() || !relationId.isValid() || tracks.size() < 2) {
        kLogger.warning() << "createGroupWithTrackComments: need at least 2 tracks and an open DB";
        return DbId();
    }

    QSqlQuery groupQuery(m_database);
    groupQuery.prepare(QStringLiteral(
            "INSERT INTO " RELATION_GROUPS_TABLE
            " (rg_rel_id, rg_comment, rg_datetime_added) "
            "VALUES (:rg_rel_id, :rg_comment, :rg_datetime_added)"));
    groupQuery.bindValue(":rg_rel_id", relationId.toVariant());
    groupQuery.bindValue(":rg_comment", comment);
    groupQuery.bindValue(":rg_datetime_added", QDateTime::currentDateTimeUtc());
    if (!groupQuery.exec()) {
        LOG_FAILED_QUERY(groupQuery);
        return DbId();
    }
    const DbId groupId(groupQuery.lastInsertId());
    if (!groupId.isValid()) {
        return DbId();
    }

    QSqlQuery trackQuery(m_database);
    trackQuery.prepare(QStringLiteral(
            "INSERT INTO " RELATION_GROUP_TRACKS_TABLE
            " (rgt_group_id, rgt_track_id, rgt_comment, rgt_datetime_added) "
            "VALUES (:rgt_group_id, :rgt_track_id, :rgt_comment, :rgt_datetime_added)"));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const GroupTrack& track : tracks) {
        trackQuery.bindValue(":rgt_group_id", groupId.toVariant());
        trackQuery.bindValue(":rgt_track_id", track.trackId.toVariant());
        trackQuery.bindValue(":rgt_comment", track.comment);
        trackQuery.bindValue(":rgt_datetime_added", now);
        if (!trackQuery.exec()) {
            LOG_FAILED_QUERY(trackQuery);
            removeGroup(groupId); // Cleanup partial group
            return DbId();
        }
    }
    return groupId;
}

bool RelationsDao::addTrackToGroup(DbId groupId, TrackId trackId, const QString& comment) const {
    if (!m_database.isOpen() || !groupId.isValid() || !trackId.isValid()) {
        return false;
    }

    {
        FwdSqlQuery exists(m_database,
                QStringLiteral("SELECT 1 FROM " RELATION_GROUP_TRACKS_TABLE
                               " WHERE rgt_group_id=:group_id AND rgt_track_id=:track_id"));
        DEBUG_ASSERT(exists.isPrepared() && !exists.hasError());
        exists.bindValue(":group_id", groupId.toVariant());
        exists.bindValue(":track_id", trackId.toVariant());
        if (exists.execPrepared() && exists.next()) {
            return true;
        }
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
            "INSERT INTO " RELATION_GROUP_TRACKS_TABLE
            " (rgt_group_id, rgt_track_id, rgt_comment, rgt_datetime_added) "
            "VALUES (:rgt_group_id, :rgt_track_id, :rgt_comment, :rgt_datetime_added)"));
    query.bindValue(":rgt_group_id", groupId.toVariant());
    query.bindValue(":rgt_track_id", trackId.toVariant());
    query.bindValue(":rgt_comment", comment);
    query.bindValue(":rgt_datetime_added", QDateTime::currentDateTimeUtc());
    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}

bool RelationsDao::removeTrackFromGroup(DbId groupId, TrackId trackId) const {
    if (!m_database.isOpen() || !groupId.isValid() || !trackId.isValid()) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
            "DELETE FROM " RELATION_GROUP_TRACKS_TABLE
            " "
            "WHERE rgt_group_id=:group_id AND rgt_track_id=:track_id"));
    query.bindValue(":group_id", groupId.toVariant());
    query.bindValue(":track_id", trackId.toVariant());

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    // A group needs at least 2 tracks: delete the group when fewer remain
    if (tracksInGroup(groupId).size() < 2) {
        return removeGroup(groupId);
    }
    return true;
}

QList<RelationsDao::TrackRelationRow> RelationsDao::relationsForTrack(TrackId trackId) const {
    QList<TrackRelationRow> rows;
    if (!m_database.isOpen() || !trackId.isValid()) {
        return rows;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral(
                    "SELECT "
                    "  relations.id AS relation_id,"
                    "  relations.rel_type AS rel_type,"
                    "  relations.rel_description AS rel_description,"
                    "  relation_groups.id AS group_id,"
                    "  relation_groups.rg_comment AS rg_comment,"
                    "  other_track.rgt_comment AS rgt_comment,"
                    "  other_track.rgt_track_id AS rgt_track_id,"
                    "  library.artist AS artist,"
                    "  library.title AS title, "
                    "  library.album AS album, "
                    "  library.filetype AS filetype, "
                    "  library.year AS year, "
                    "  library.bpm AS bpm, "
                    "  library.key AS key, library.key_id AS key_id "
                    "FROM " RELATION_GROUP_TRACKS_TABLE " AS self_track "
                    "JOIN " RELATION_GROUPS_TABLE " AS relation_groups "
                    "  ON relation_groups.id = self_track.rgt_group_id "
                    "JOIN " RELATIONS_TABLE " AS relations "
                    "  ON relations.id = relation_groups.rg_rel_id "
                    "JOIN " RELATION_GROUP_TRACKS_TABLE " AS other_track "
                    "  ON other_track.rgt_group_id = relation_groups.id "
                    " AND other_track.rgt_track_id <> self_track.rgt_track_id "
                    "JOIN library "
                    "  ON library.id = other_track.rgt_track_id "
                    "WHERE self_track.rgt_track_id=:track_id "
                    "ORDER BY relations.rel_type COLLATE NOCASE, "
                    "relations.rel_type, relation_groups.id, "
                    "library.artist, library.title, library.album, "
                    "library.year"));

    DEBUG_ASSERT(query.isPrepared() && !query.hasError());
    query.bindValue(":track_id", trackId.toVariant());

    if (!query.execPrepared()) {
        kLogger.warning() << "relationsForTrack failed for track" << trackId;
        return rows;
    }

    while (query.next()) {
        const QSqlRecord rowRecord = query.record();
        rows.append(TrackRelationRow{
                DbId(rowRecord.value(QStringLiteral("relation_id"))),
                rowRecord.value(QStringLiteral("rel_type")).toString(),
                rowRecord.value(QStringLiteral("rel_description")).toString(),
                DbId(rowRecord.value(QStringLiteral("group_id"))),
                rowRecord.value(QStringLiteral("rg_comment")).toString(),
                rowRecord.value(QStringLiteral("rgt_comment")).toString(),
                TrackId(rowRecord.value(QStringLiteral("rgt_track_id"))),
                rowRecord.value(QStringLiteral("artist")).toString(),
                rowRecord.value(QStringLiteral("title")).toString(),
                rowRecord.value(QStringLiteral("album")).toString(),
                rowRecord.value(QStringLiteral("filetype")).toString(),
                rowRecord.value(QStringLiteral("year")).toString(),
                rowRecord.value(QStringLiteral("bpm")).toString(),
                rowRecord.value(QStringLiteral("key")).toString(),
                rowRecord.value(QStringLiteral("key_id")).toString(),
        });
    }
    return rows;
}

RelationsDao::RelationGroup RelationsDao::getGroupById(DbId groupId) const {
    if (!m_database.isOpen() || !groupId.isValid()) {
        return RelationGroup{};
    }

    FwdSqlQuery query(m_database,
            QStringLiteral(
                    "SELECT * FROM " RELATION_GROUPS_TABLE " WHERE id=:id"));
    query.bindValue(":id", groupId.toVariant());
    if (query.execPrepared() && query.next()) {
        return relationGroupFromRow(query.record());
    }
    return RelationGroup{};
}

void RelationsDao::repairDatabase(const QSqlDatabase& database) const {
    // NOTE: No transactions, all queries are independent maintenance
    // operations (same as the other repairDatabase() functions).
    // The passed database is used instead of m_database, because the DAOs
    // are not necessarily connected yet when this is called.

    // Tracks of relation groups
    {
        // Remove library purged tracks from relation groups
        FwdSqlQuery query(database,
                QStringLiteral("DELETE FROM " RELATION_GROUP_TRACKS_TABLE
                               " WHERE rgt_track_id NOT IN (SELECT id FROM " LIBRARY_TABLE ")"));
        if (query.execPrepared() && (query.numRowsAffected() > 0)) {
            kLogger.warning() << "Removed" << query.numRowsAffected()
                              << "library purged tracks from relation groups";
        }
    }
    {
        // Remove the tracks of groups that refer to a non-existent relation type
        FwdSqlQuery query(database,
                QStringLiteral("DELETE FROM " RELATION_GROUP_TRACKS_TABLE
                               " WHERE rgt_group_id IN (SELECT id FROM " RELATION_GROUPS_TABLE
                               " WHERE rg_rel_id NOT IN (SELECT id FROM " RELATIONS_TABLE "))"));
        if (query.execPrepared() && (query.numRowsAffected() > 0)) {
            kLogger.warning() << "Removed" << query.numRowsAffected()
                              << "tracks from relation groups of non-existent relation types";
        }
    }
    {
        // Delete groups of non-existent relation types
        FwdSqlQuery query(database,
                QStringLiteral("DELETE FROM " RELATION_GROUPS_TABLE
                               " WHERE rg_rel_id NOT IN (SELECT id FROM " RELATIONS_TABLE ")"));
        if (query.execPrepared() && (query.numRowsAffected() > 0)) {
            kLogger.warning() << "Deleted" << query.numRowsAffected()
                              << "relation groups of non-existent relation types";
        }
    }
    {
        // Remove tracks from non-existent groups
        FwdSqlQuery query(database,
                QStringLiteral("DELETE FROM " RELATION_GROUP_TRACKS_TABLE
                               " WHERE rgt_group_id NOT IN (SELECT id "
                               "FROM " RELATION_GROUPS_TABLE ")"));
        if (query.execPrepared() && (query.numRowsAffected() > 0)) {
            kLogger.warning() << "Removed" << query.numRowsAffected()
                              << "tracks from non-existent relation groups";
        }
    }

    // A relation group needs at least 2 tracks
    {
        // Remove the single track of groups that have fewer than 2 tracks left
        FwdSqlQuery query(database,
                QStringLiteral("DELETE FROM " RELATION_GROUP_TRACKS_TABLE
                               " WHERE rgt_group_id IN (SELECT rgt_group_id "
                               "FROM " RELATION_GROUP_TRACKS_TABLE
                               " GROUP BY rgt_group_id HAVING COUNT(*) < 2)"));
        if (query.execPrepared() && (query.numRowsAffected() > 0)) {
            kLogger.warning() << "Removed" << query.numRowsAffected()
                              << "tracks from relation groups with fewer than 2 tracks";
        }
    }
    {
        // Delete groups without tracks
        FwdSqlQuery query(database,
                QStringLiteral("DELETE FROM " RELATION_GROUPS_TABLE
                               " WHERE id NOT IN (SELECT rgt_group_id "
                               "FROM " RELATION_GROUP_TRACKS_TABLE ")"));
        if (query.execPrepared() && (query.numRowsAffected() > 0)) {
            kLogger.warning() << "Deleted" << query.numRowsAffected()
                              << "relation groups without tracks";
        }
    }
}

QList<RelationsDao::RelationGroup> RelationsDao::allGroups() const {
    QList<RelationGroup> groups;
    if (!m_database.isOpen()) {
        return groups;
    }

    FwdSqlQuery query(m_database,
            QStringLiteral(
                    "SELECT * FROM " RELATION_GROUPS_TABLE " ORDER BY id"));
    if (query.execPrepared()) {
        while (query.next()) {
            groups.append(relationGroupFromRow(query.record()));
        }
    }
    return groups;
}
