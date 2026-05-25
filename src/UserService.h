#ifndef USERSERVICE_H
#define USERSERVICE_H

#include <array>
#include <vector>

#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>
#include <QString>
#include <QByteArray>

class QSqlDatabase;

/// 人脸 1:N 比对用的一条库记录（ArcFace 512 维，已 L2 归一化）
struct FaceGalleryEntry {
    int userId = -1;
    int faceId = -1;
    QString name;
    std::array<float, 512> vec{};
};

/**
 * @brief 用户管理服务 (SQLite 数据库)
 *
 * 管理门锁用户的增删查改，使用 SQLite 数据库持久化。
 * 表结构：
 * - users: id, name, pin, is_admin, created_at
 * - user_faces: user_id, face_id, embedding (512×float32 BLOB，可选)
 * - user_fingerprints: user_id, fingerprint_id
 *
 * 第一个添加的用户自动成为管理员。
 */
class UserService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList users      READ users      NOTIFY usersChanged)
    Q_PROPERTY(int          userCount  READ userCount  NOTIFY usersChanged)
    Q_PROPERTY(int          nextUserId READ nextUserId NOTIFY usersChanged)

public:
    explicit UserService(QObject *parent = nullptr);
    ~UserService() override;

    QVariantList users() const;
    int userCount() const;
    int nextUserId() const;

    /// 创建新用户，返回分配的 userId（第一个用户自动成为管理员）
    Q_INVOKABLE int  addUser(const QString &name = "");
    /// 删除用户
    Q_INVOKABLE bool removeUser(int userId);
    /// 设置用户显示名称（trim 后非空）
    Q_INVOKABLE bool setUserName(int userId, const QString &name);
    /// 获取用户信息
    Q_INVOKABLE QVariantMap getUser(int userId) const;

    /// 给用户添加指纹 ID
    Q_INVOKABLE bool addFingerprint(int userId, int fingerprintId);
    /// 给用户添加人脸 ID
    Q_INVOKABLE bool addFace(int userId, int faceId);
    /// 设置用户 PIN 密码
    Q_INVOKABLE bool setPin(int userId, const QString &pin);

    /// 通过 PIN 查找用户
    Q_INVOKABLE int  findUserByPin(const QString &pin) const;
    /// 通过指纹 ID 查找用户
    Q_INVOKABLE int  findUserByFingerprint(int fingerprintId) const;
    /// 通过人脸 ID 查找用户
    Q_INVOKABLE int  findUserByFace(int faceId) const;

    /// 写入 / 更新人脸向量（512 维 float32，2048 字节），并保证 user_faces 行存在
    Q_INVOKABLE bool upsertUserFaceEmbedding(int userId, int faceSlot, const QByteArray &embedding);

    /// 是否至少有一条已登记的人脸向量（用于判断是否可启动人脸验证）
    Q_INVOKABLE bool hasFaceEmbeddings() const;

    /// 加载全部人脸向量供 NPU 流水线 1:N 比对（仅 C++ 调用）
    void loadFaceGallery(std::vector<FaceGalleryEntry> &out) const;

    /// 检查用户是否为管理员
    Q_INVOKABLE bool isAdmin(int userId) const;
    /// 获取管理员用户 ID (第一个用户)
    Q_INVOKABLE int  adminUserId() const;

signals:
    void usersChanged();
    void userAdded(int userId, const QString &name);
    void userRemoved(int userId);

private:
    void initDatabase();
    QString dbPath() const;
    QVariantMap buildUserMap(int userId) const;

    QString m_dbConnectionName;
};

#endif // USERSERVICE_H
