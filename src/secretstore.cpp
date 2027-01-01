#include "secretstore.h"

#include "envgate.h"

#include <QCoreApplication>
#include <QSettings>

#if defined(Q_OS_WIN)
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
#include <windows.h>
#include <wincred.h>
// clang-format on
#elif defined(Q_OS_MACOS)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif defined(Q_OS_LINUX)
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QMap>
#endif

namespace {

#if defined(Q_OS_WIN)
// Windows Credential Manager: one generic credential per secret,
// kept for this user on this computer.
class WindowsKeychain : public SecretStore::Keychain
{
public:
    bool available() override { return true; }
    bool read(const QString &key, QString *value) override
    {
        PCREDENTIALW credential = nullptr;
        const std::wstring target = targetName(key);
        if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &credential))
            return false;
        *value = QString::fromUtf8(reinterpret_cast<const char *>(credential->CredentialBlob),
                                   int(credential->CredentialBlobSize));
        CredFree(credential);
        return true;
    }
    bool write(const QString &key, const QString &value) override
    {
        const QByteArray blob = value.toUtf8();
        const std::wstring target = targetName(key);
        std::wstring user = L"LangPlayer";
        CREDENTIALW credential{};
        credential.Type = CRED_TYPE_GENERIC;
        credential.TargetName = const_cast<LPWSTR>(target.c_str());
        credential.CredentialBlobSize = DWORD(blob.size());
        credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(blob.constData()));
        credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
        credential.UserName = user.data();
        return CredWriteW(&credential, 0) != FALSE;
    }
    bool remove(const QString &key) override
    {
        const std::wstring target = targetName(key);
        return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) != FALSE || GetLastError() == ERROR_NOT_FOUND;
    }

private:
    static std::wstring targetName(const QString &key) { return (QStringLiteral("LangPlayer/") + key).toStdWString(); }
};
#elif defined(Q_OS_MACOS)
// macOS Keychain: one generic-password item per secret, service
// "LangPlayer", account = the secret key.
class MacKeychain : public SecretStore::Keychain
{
public:
    bool available() override { return true; }
    bool read(const QString &key, QString *value) override
    {
        CFMutableDictionaryRef query = baseQuery(key);
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
        CFTypeRef result = nullptr;
        const OSStatus status = SecItemCopyMatching(query, &result);
        CFRelease(query);
        if (status != errSecSuccess || !result)
            return false;
        const auto data = static_cast<CFDataRef>(result);
        *value = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), int(CFDataGetLength(data)));
        CFRelease(result);
        return true;
    }
    bool write(const QString &key, const QString &value) override
    {
        const QByteArray utf8 = value.toUtf8();
        CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(utf8.constData()), CFIndex(utf8.size()));
        CFMutableDictionaryRef query = baseQuery(key);
        CFMutableDictionaryRef update =
            CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(update, kSecValueData, data);
        OSStatus status = SecItemUpdate(query, update);
        if (status == errSecItemNotFound) {
            CFDictionarySetValue(query, kSecValueData, data);
            status = SecItemAdd(query, nullptr);
        }
        CFRelease(update);
        CFRelease(query);
        CFRelease(data);
        return status == errSecSuccess;
    }
    bool remove(const QString &key) override
    {
        CFMutableDictionaryRef query = baseQuery(key);
        const OSStatus status = SecItemDelete(query);
        CFRelease(query);
        return status == errSecSuccess || status == errSecItemNotFound;
    }

private:
    static CFMutableDictionaryRef baseQuery(const QString &key)
    {
        CFMutableDictionaryRef query =
            CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
        CFStringRef service = CFStringCreateWithCString(nullptr, "LangPlayer", kCFStringEncodingUTF8);
        CFDictionarySetValue(query, kSecAttrService, service);
        CFRelease(service);
        const QByteArray account = key.toUtf8();
        CFStringRef accountRef = CFStringCreateWithCString(nullptr, account.constData(), kCFStringEncodingUTF8);
        CFDictionarySetValue(query, kSecAttrAccount, accountRef);
        CFRelease(accountRef);
        return query;
    }
};
#elif defined(Q_OS_LINUX)
// Linux Secret Service (org.freedesktop.secrets) over the session
// D-Bus: GNOME Keyring, KWallet, KeePassXC and others provide it.
// The "plain" session algorithm is used: the secret travels over the
// user's own session bus to the keyring daemon, the same channel
// other local apps use; it is never sent over a network. A locked
// keyring that would need an unlock prompt is treated as unavailable
// (plain fallback, clearly reported) rather than popping a prompt up
// from a settings read.
struct SecretServiceSecret {
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString contentType;
};
QDBusArgument &operator<<(QDBusArgument &argument, const SecretServiceSecret &secret)
{
    argument.beginStructure();
    argument << secret.session << secret.parameters << secret.value << secret.contentType;
    argument.endStructure();
    return argument;
}
const QDBusArgument &operator>>(const QDBusArgument &argument, SecretServiceSecret &secret)
{
    argument.beginStructure();
    argument >> secret.session >> secret.parameters >> secret.value >> secret.contentType;
    argument.endStructure();
    return argument;
}

class LinuxKeychain : public SecretStore::Keychain
{
public:
    bool available() override { return !m_failed && !sessionPath().isEmpty(); }

    bool read(const QString &key, QString *value) override
    {
        const QString item = findItem(key);
        if (item.isEmpty())
            return false;
        QDBusInterface itemInterface(QStringLiteral("org.freedesktop.secrets"), item,
                                     QStringLiteral("org.freedesktop.Secret.Item"), QDBusConnection::sessionBus());
        itemInterface.setTimeout(3000);
        const QDBusMessage reply =
            itemInterface.call(QStringLiteral("GetSecret"), QVariant::fromValue(QDBusObjectPath(sessionPath())));
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return false;
        const SecretServiceSecret secret =
            qdbus_cast<SecretServiceSecret>(reply.arguments().first().value<QDBusArgument>());
        *value = QString::fromUtf8(secret.value);
        return true;
    }

    bool write(const QString &key, const QString &value) override
    {
        if (!available())
            return false;
        QMap<QString, QVariant> properties;
        properties.insert(QStringLiteral("org.freedesktop.Secret.Item.Label"),
                          QStringLiteral("LangPlayer: %1").arg(key));
        properties.insert(QStringLiteral("org.freedesktop.Secret.Item.Attributes"),
                          QVariant::fromValue(attributes(key)));
        SecretServiceSecret secret{
            QDBusObjectPath(sessionPath()), {}, value.toUtf8(), QStringLiteral("text/plain; charset=utf8")};
        QDBusInterface collection(QStringLiteral("org.freedesktop.secrets"),
                                  QStringLiteral("/org/freedesktop/secrets/aliases/default"),
                                  QStringLiteral("org.freedesktop.Secret.Collection"), QDBusConnection::sessionBus());
        collection.setTimeout(3000);
        const QDBusMessage reply = collection.call(QStringLiteral("CreateItem"), QVariant::fromValue(properties),
                                                   QVariant::fromValue(secret), true);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2) {
            m_failed = true; // plain fallback for this session
            return false;
        }
        // A prompt path other than "/" means the keyring is locked and
        // wants the user; do not pop that up from here.
        return reply.arguments().at(1).value<QDBusObjectPath>().path() == QStringLiteral("/");
    }

    bool remove(const QString &key) override
    {
        const QString item = findItem(key);
        if (item.isEmpty())
            return true; // nothing stored
        QDBusInterface itemInterface(QStringLiteral("org.freedesktop.secrets"), item,
                                     QStringLiteral("org.freedesktop.Secret.Item"), QDBusConnection::sessionBus());
        itemInterface.setTimeout(3000);
        const QDBusMessage reply = itemInterface.call(QStringLiteral("Delete"));
        return reply.type() == QDBusMessage::ReplyMessage;
    }

private:
    static QMap<QString, QString> attributes(const QString &key)
    {
        return {{QStringLiteral("application"), QStringLiteral("LangPlayer")}, {QStringLiteral("key"), key}};
    }
    QString sessionPath()
    {
        if (m_sessionChecked)
            return m_session;
        m_sessionChecked = true;
        qDBusRegisterMetaType<SecretServiceSecret>();
        // SearchItems takes a{ss}, CreateItem a{sv}: without these
        // registrations Qt refuses to marshal the calls ("QMap type
        // not registered") and every keychain read/write fails.
        qDBusRegisterMetaType<QMap<QString, QString>>();
        qDBusRegisterMetaType<QMap<QString, QVariant>>();
        if (!QDBusConnection::sessionBus().isConnected())
            return {};
        QDBusInterface service(QStringLiteral("org.freedesktop.secrets"), QStringLiteral("/org/freedesktop/secrets"),
                               QStringLiteral("org.freedesktop.Secret.Service"), QDBusConnection::sessionBus());
        if (!service.isValid())
            return {};
        service.setTimeout(3000);
        const QDBusMessage reply = service.call(QStringLiteral("OpenSession"), QStringLiteral("plain"),
                                                QVariant::fromValue(QDBusVariant(QString())));
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2)
            return {};
        m_session = reply.arguments().at(1).value<QDBusObjectPath>().path();
        return m_session;
    }
    QString findItem(const QString &key)
    {
        if (!available())
            return {};
        QDBusInterface service(QStringLiteral("org.freedesktop.secrets"), QStringLiteral("/org/freedesktop/secrets"),
                               QStringLiteral("org.freedesktop.Secret.Service"), QDBusConnection::sessionBus());
        service.setTimeout(3000);
        const QDBusMessage reply = service.call(QStringLiteral("SearchItems"), QVariant::fromValue(attributes(key)));
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
            m_failed = true;
            return {};
        }
        const QList<QDBusObjectPath> unlocked =
            qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().first().value<QDBusArgument>());
        return unlocked.isEmpty() ? QString() : unlocked.first().path();
    }

    bool m_sessionChecked = false;
    bool m_failed = false;
    QString m_session;
};
#else
class NoKeychain : public SecretStore::Keychain
{
public:
    bool available() override { return false; }
    bool read(const QString &, QString *) override { return false; }
    bool write(const QString &, const QString &) override { return false; }
    bool remove(const QString &) override { return false; }
};
#endif

std::unique_ptr<SecretStore::Keychain> makeNativeKeychain()
{
    // Explicit opt-out (also used by tests): plain settings storage,
    // reported as the plain fallback, never as secure.
    if (EnvGate::devEnv("LANGPLAYER_SECRET_STORE") == QStringLiteral("plain"))
        return nullptr;
#if defined(Q_OS_WIN)
    return std::make_unique<WindowsKeychain>();
#elif defined(Q_OS_MACOS)
    return std::make_unique<MacKeychain>();
#elif defined(Q_OS_LINUX)
    return std::make_unique<LinuxKeychain>();
#else
    return std::make_unique<NoKeychain>();
#endif
}

} // namespace

SecretStore::SecretStore(QObject *parent)
    : QObject(parent)
{}

SecretStore *SecretStore::instance()
{
    static SecretStore *store = new SecretStore(QCoreApplication::instance());
    return store;
}

SecretStore::Keychain *SecretStore::keychain()
{
    if (!m_keychainSet) {
        m_keychainSet = true;
        m_keychain = makeNativeKeychain();
    }
    return m_keychain.get(); // nullptr only for the explicit plain opt-out
}

void SecretStore::setKeychainForTesting(std::unique_ptr<Keychain> keychain)
{
    m_keychain = std::move(keychain);
    m_keychainSet = true;
    m_cache.clear();
    setBackend(Backend::Unknown);
}

void SecretStore::setBackend(Backend backend)
{
    if (m_backend == backend)
        return;
    m_backend = backend;
    emit backendChanged();
}

QString SecretStore::statusText() const
{
    switch (m_backend) {
    case Backend::Keychain:
        return tr("Keys and sign-in secrets are kept in this computer's keychain.");
    case Backend::PlainFallback:
        return tr("No keychain is available on this computer, so keys and sign-in secrets are "
                  "kept in LangPlayer's settings file on this computer only. They never go into "
                  "a backup file.");
    case Backend::Unknown:
        return tr("Keys and sign-in secrets are kept in this computer's keychain when one is "
                  "available, and otherwise in LangPlayer's settings file on this computer only.");
    }
    return {};
}

QString SecretStore::read(const QString &key, const QString &plainSettingsKey)
{
    const auto cached = m_cache.constFind(key);
    if (cached != m_cache.constEnd())
        return cached.value();

    QSettings settings;
    const QString plain = settings.value(plainSettingsKey).toString();
    QString value;
    Keychain *chain = keychain();
    if (chain && chain->available()) {
        setBackend(Backend::Keychain);
        if (chain->read(key, &value)) {
            if (!plain.isEmpty()) { // a stale plain copy must not linger
                settings.remove(plainSettingsKey);
                settings.sync();
            }
        } else if (!plain.isEmpty()) {
            // Migrate the old plain copy into the keychain; only drop
            // it once the keychain has it.
            value = plain;
            if (chain->write(key, plain)) {
                settings.remove(plainSettingsKey);
                settings.sync();
            } else {
                setBackend(Backend::PlainFallback);
            }
        }
    } else {
        setBackend(Backend::PlainFallback);
        value = plain;
    }
    m_cache.insert(key, value);
    return value;
}

void SecretStore::write(const QString &key, const QString &plainSettingsKey, const QString &value)
{
    if (value.isEmpty()) {
        remove(key, plainSettingsKey);
        return;
    }
    QSettings settings;
    Keychain *chain = keychain();
    if (chain && chain->available() && chain->write(key, value)) {
        setBackend(Backend::Keychain);
        settings.remove(plainSettingsKey);
    } else {
        // Plain fallback, clearly reported by statusText().
        setBackend(Backend::PlainFallback);
        settings.setValue(plainSettingsKey, value);
    }
    settings.sync();
    m_cache.insert(key, value);
}

void SecretStore::remove(const QString &key, const QString &plainSettingsKey)
{
    QSettings settings;
    settings.remove(plainSettingsKey);
    settings.sync();
    if (Keychain *chain = keychain(); chain && chain->available())
        chain->remove(key);
    m_cache.remove(key);
}
