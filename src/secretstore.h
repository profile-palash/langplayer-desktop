#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <memory>

// Where LangPlayer keeps secrets on this computer (issue #188):
// password-type add-on settings (API keys) and the Google sign-in
// refresh token. These used to sit as plain text in the settings
// file. Now they go to the operating system's keychain when one is
// available:
//   Windows  Credential Manager (CredWrite/CredRead)
//   macOS    Keychain (Security framework, generic password)
//   Linux    Secret Service over the session D-Bus (GNOME Keyring,
//            KWallet's Secret Service interface, KeePassXC, ...)
// No new library is bundled for this; each platform uses the system
// service directly.
//
// Plain fallback, clearly: when no keychain is available (no Secret
// Service on Linux, a locked keyring that would need a prompt, or a
// keychain write that fails), the secret is stored in the settings
// file exactly as before, and statusText() says so in plain words so
// Settings can show it. The fallback is never presented as secure.
// Secrets never travel in backups either way (backup export already
// excludes add-on settings and Google sign-in).
//
// Migration: a secret still sitting in the settings file is moved
// into the keychain on first read/write once a keychain is available,
// and the plain copy is removed. If the move fails the plain copy
// stays, so nothing is lost.
class SecretStore : public QObject
{
    Q_OBJECT

public:
    enum class Backend {
        Keychain,      // OS keychain read/write worked
        PlainFallback, // no usable keychain: settings file, as before
        Unknown,       // not probed yet (no secret read or written)
    };
    Q_ENUM(Backend)

    static SecretStore *instance();

    // `key` names the secret in the keychain (for example
    // "plugin/org.example.addon/apiKey" or "google/refreshToken").
    // `plainSettingsKey` is where older versions stored it in
    // QSettings; it is the migration source and the plain-fallback
    // location.
    QString read(const QString &key, const QString &plainSettingsKey);
    void write(const QString &key, const QString &plainSettingsKey, const QString &value);
    void remove(const QString &key, const QString &plainSettingsKey);

    Backend backend() const { return m_backend; }
    // Plain words for Settings: where secrets are kept right now.
    QString statusText() const;

    // Test seam: replace the OS keychain with a fake. A fake that
    // reports unavailable exercises the plain fallback; a fake that
    // stores in memory exercises migration. Never used in the app.
    struct Keychain {
        virtual ~Keychain() = default;
        virtual bool available() = 0;
        virtual bool read(const QString &key, QString *value) = 0; // false: absent or error
        virtual bool write(const QString &key, const QString &value) = 0;
        virtual bool remove(const QString &key) = 0;
    };
    void setKeychainForTesting(std::unique_ptr<Keychain> keychain);

signals:
    void backendChanged();

private:
    explicit SecretStore(QObject *parent = nullptr);
    Keychain *keychain();
    void setBackend(Backend backend);

    std::unique_ptr<Keychain> m_keychain;
    bool m_keychainSet = false;
    Backend m_backend = Backend::Unknown;
    // Values read or written this run, so repeated lookups (add-on
    // settings are read on every use) never re-ask the keychain.
    QHash<QString, QString> m_cache;
};
