#include "UserService.h"

#include <cmath>
#include <cstring>

#include <QStandardPaths>
#include <QDir>
#include <QDebug>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QDateTime>

UserService::UserService(QObject *parent)
    : QObject(parent)
{
    m_dbConnectionName = "IntelligentDoor_UserDB";
    initDatabase();
}

UserService::~UserService()
{
    {
        QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
        if (db.isOpen()) db.close();
    }
    QSqlDatabase::removeDatabase(m_dbConnectionName);
}

QString UserService::dbPath() const
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + "/intelligentdoor.db";
}

void UserService::initDatabase()
{
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", m_dbConnectionName);
    db.setDatabaseName(dbPath());

    if (!db.open()) {
        qWarning() << "[UserService] Failed to open database:" << db.lastError().text();
        return;
    }

    QSqlQuery q(db);

    // 用户表
    q.exec("CREATE TABLE IF NOT EXISTS users ("
           "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
           "  name TEXT NOT NULL DEFAULT '',"
           "  pin TEXT DEFAULT '',"
           "  is_admin INTEGER DEFAULT 0,"
           "  created_at TEXT DEFAULT (datetime('now','localtime'))"
           ")");

    // 人脸关联表
    q.exec("CREATE TABLE IF NOT EXISTS user_faces ("
           "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
           "  user_id INTEGER NOT NULL,"
           "  face_id INTEGER NOT NULL,"
           "  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE,"
           "  UNIQUE(user_id, face_id)"
           ")");

    // 指纹关联表
    q.exec("CREATE TABLE IF NOT EXISTS user_fingerprints ("
           "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
           "  user_id INTEGER NOT NULL,"
           "  fingerprint_id INTEGER NOT NULL,"
           "  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE,"
           "  UNIQUE(user_id, fingerprint_id)"
           ")");

    // 启用外键约束
    q.exec("PRAGMA foreign_keys = ON");

    // 迁移：为人脸表增加 ArcFace 向量列（旧库无此列）
    {
        QSqlQuery pq(db);
        pq.exec("PRAGMA table_info(user_faces)");
        bool hasEmbeddingCol = false;
        while (pq.next()) {
            if (pq.value(1).toString() == QLatin1String("embedding"))
                hasEmbeddingCol = true;
        }
        if (!hasEmbeddingCol) {
            QSqlQuery aq(db);
            if (!aq.exec("ALTER TABLE user_faces ADD COLUMN embedding BLOB")) {
                qWarning() << "[UserService] ALTER user_faces.embedding failed:"
                           << aq.lastError().text();
            } else {
                qDebug() << "[UserService] Migrated user_faces.embedding column";
            }
        }
    }

    qDebug() << "[UserService] Database initialized:" << dbPath();
}

// ── 公开接口 ──────────────────────────────────────────────

QVariantList UserService::users() const
{
    QVariantList list;
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.exec("SELECT id FROM users ORDER BY id");
    while (q.next()) {
        list.append(buildUserMap(q.value(0).toInt()));
    }
    return list;
}

int UserService::userCount() const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.exec("SELECT COUNT(*) FROM users");
    if (q.next()) return q.value(0).toInt();
    return 0;
}

int UserService::nextUserId() const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.exec("SELECT COALESCE(MAX(id), 0) + 1 FROM users");
    if (q.next()) return q.value(0).toInt();
    return 1;
}

int UserService::addUser(const QString &name)
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);

    // 第一个用户自动成为管理员
    bool isFirstUser = (userCount() == 0);

    QString userName = name.isEmpty() ? QStringLiteral("用户%1").arg(nextUserId()) : name;

    q.prepare("INSERT INTO users (name, is_admin) VALUES (?, ?)");
    q.addBindValue(userName);
    q.addBindValue(isFirstUser ? 1 : 0);

    if (!q.exec()) {
        qWarning() << "[UserService] addUser failed:" << q.lastError().text();
        return -1;
    }

    int userId = q.lastInsertId().toInt();
    emit usersChanged();
    emit userAdded(userId, userName);

    qDebug() << "[UserService] Added user" << userId << userName
             << (isFirstUser ? "(admin)" : "");
    return userId;
}

bool UserService::removeUser(int userId)
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("DELETE FROM users WHERE id = ?");
    q.addBindValue(userId);
    if (!q.exec() || q.numRowsAffected() == 0) return false;

    emit usersChanged();
    emit userRemoved(userId);
    qDebug() << "[UserService] Removed user" << userId;
    return true;
}

bool UserService::setUserName(int userId, const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        qWarning() << "[UserService] setUserName: empty name";
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("UPDATE users SET name = ? WHERE id = ?");
    q.addBindValue(trimmed);
    q.addBindValue(userId);
    if (!q.exec() || q.numRowsAffected() == 0) {
        qWarning() << "[UserService] setUserName failed:" << q.lastError().text();
        return false;
    }
    emit usersChanged();
    qDebug() << "[UserService] User" << userId << "renamed to" << trimmed;
    return true;
}

QVariantMap UserService::getUser(int userId) const
{
    return buildUserMap(userId);
}

bool UserService::addFingerprint(int userId, int fingerprintId)
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("INSERT OR IGNORE INTO user_fingerprints (user_id, fingerprint_id) VALUES (?, ?)");
    q.addBindValue(userId);
    q.addBindValue(fingerprintId);
    if (!q.exec()) return false;
    emit usersChanged();
    return true;
}

bool UserService::addFace(int userId, int faceId)
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("INSERT OR IGNORE INTO user_faces (user_id, face_id) VALUES (?, ?)");
    q.addBindValue(userId);
    q.addBindValue(faceId);
    if (!q.exec()) return false;
    emit usersChanged();
    return true;
}

bool UserService::setPin(int userId, const QString &pin)
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("UPDATE users SET pin = ? WHERE id = ?");
    q.addBindValue(pin);
    q.addBindValue(userId);
    if (!q.exec() || q.numRowsAffected() == 0) return false;
    emit usersChanged();
    return true;
}

int UserService::findUserByPin(const QString &pin) const
{
    if (pin.isEmpty()) return -1;
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("SELECT id FROM users WHERE pin = ? LIMIT 1");
    q.addBindValue(pin);
    if (q.exec() && q.next()) return q.value(0).toInt();
    return -1;
}

int UserService::findUserByFingerprint(int fingerprintId) const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("SELECT user_id FROM user_fingerprints WHERE fingerprint_id = ? LIMIT 1");
    q.addBindValue(fingerprintId);
    if (q.exec() && q.next()) return q.value(0).toInt();
    return -1;
}

int UserService::findUserByFace(int faceId) const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("SELECT user_id FROM user_faces WHERE face_id = ? LIMIT 1");
    q.addBindValue(faceId);
    if (q.exec() && q.next()) return q.value(0).toInt();
    return -1;
}

bool UserService::upsertUserFaceEmbedding(int userId, int faceSlot, const QByteArray &embedding)
{
    if (embedding.size() != 512 * static_cast<int>(sizeof(float))) {
        qWarning() << "[UserService] upsertUserFaceEmbedding: bad size" << embedding.size();
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("INSERT INTO user_faces (user_id, face_id, embedding) VALUES (?, ?, ?) "
              "ON CONFLICT(user_id, face_id) DO UPDATE SET embedding = excluded.embedding");
    q.addBindValue(userId);
    q.addBindValue(faceSlot);
    q.addBindValue(embedding);
    if (!q.exec()) {
        qWarning() << "[UserService] upsertUserFaceEmbedding failed:" << q.lastError().text();
        return false;
    }
    emit usersChanged();
    return true;
}

bool UserService::hasFaceEmbeddings() const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    if (!q.exec("SELECT 1 FROM user_faces WHERE embedding IS NOT NULL "
                "AND length(embedding) = 2048 LIMIT 1"))
        return false;
    return q.next();
}

void UserService::loadFaceGallery(std::vector<FaceGalleryEntry> &out) const
{
    out.clear();
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.exec("SELECT uf.user_id, uf.face_id, u.name, uf.embedding "
           "FROM user_faces uf JOIN users u ON u.id = uf.user_id "
           "WHERE uf.embedding IS NOT NULL AND length(uf.embedding) = 2048");
    while (q.next()) {
        FaceGalleryEntry e;
        e.userId = q.value(0).toInt();
        e.faceId = q.value(1).toInt();
        e.name   = q.value(2).toString();
        const QByteArray blob = q.value(3).toByteArray();
        if (blob.size() != 512 * static_cast<int>(sizeof(float)))
            continue;
        std::memcpy(e.vec.data(), blob.constData(), blob.size());
        double s2 = 0.0;
        for (float v : e.vec)
            s2 += static_cast<double>(v) * static_cast<double>(v);
        const float inv = static_cast<float>(1.0 / (std::sqrt(s2) + 1e-6));
        for (float &v : e.vec)
            v *= inv;
        out.push_back(std::move(e));
    }
}

bool UserService::isAdmin(int userId) const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.prepare("SELECT is_admin FROM users WHERE id = ?");
    q.addBindValue(userId);
    if (q.exec() && q.next()) return q.value(0).toBool();
    return false;
}

int UserService::adminUserId() const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);
    QSqlQuery q(db);
    q.exec("SELECT id FROM users WHERE is_admin = 1 ORDER BY id LIMIT 1");
    if (q.next()) return q.value(0).toInt();
    return -1;
}

// ── 内部辅助 ──────────────────────────────────────────────

QVariantMap UserService::buildUserMap(int userId) const
{
    QSqlDatabase db = QSqlDatabase::database(m_dbConnectionName);

    QVariantMap map;
    QSqlQuery q(db);
    q.prepare("SELECT id, name, pin, is_admin, created_at FROM users WHERE id = ?");
    q.addBindValue(userId);
    if (!q.exec() || !q.next()) return map;

    map["id"] = q.value(0).toInt();
    map["name"] = q.value(1).toString();
    map["pin"] = q.value(2).toString();
    map["isAdmin"] = q.value(3).toBool();
    map["createdAt"] = q.value(4).toString();
    map["hasPin"] = !q.value(2).toString().isEmpty();

    // 指纹列表
    QVariantList fpList;
    QSqlQuery fq(db);
    fq.prepare("SELECT fingerprint_id FROM user_fingerprints WHERE user_id = ?");
    fq.addBindValue(userId);
    if (fq.exec()) {
        while (fq.next()) fpList.append(fq.value(0).toInt());
    }
    map["fingerprintIds"] = fpList;
    map["hasFingerprint"] = !fpList.isEmpty();

    // 人脸列表
    QVariantList faceList;
    QSqlQuery facq(db);
    facq.prepare("SELECT face_id FROM user_faces WHERE user_id = ?");
    facq.addBindValue(userId);
    if (facq.exec()) {
        while (facq.next()) faceList.append(facq.value(0).toInt());
    }
    map["faceIds"] = faceList;
    map["hasFace"] = !faceList.isEmpty();

    return map;
}
