#include "cloud/CloudKeys.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>
#pragma comment(lib, "advapi32.lib")
#endif

namespace cloudkeys {

namespace {

QString testStoreFile()
{
    const QString folder = qEnvironmentVariable("TVE_KEY_STORE");
    if (folder.isEmpty())
        return {};
    return QDir(folder).filePath(QStringLiteral("keys.json"));
}

QString fallbackStoreFile()
{
    const QString custom = testStoreFile();
    if (!custom.isEmpty())
        return custom;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return QDir(dir).filePath(QStringLiteral("cloud-keys.json"));
}

QJsonObject loadJson(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool saveJson(const QString& path, const QJsonObject& obj, QString* error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

#ifdef _WIN32
std::wstring credTarget(const QString& provider)
{
    return (QStringLiteral("TechieVideoEditor/") + provider).toStdWString();
}
#endif

} // namespace

bool store(const QString& provider, const QString& key, QString* error)
{
    if (provider.isEmpty())
        return false;
    if (!testStoreFile().isEmpty()) {
        QJsonObject obj = loadJson(testStoreFile());
        obj.insert(provider, key);
        return saveJson(testStoreFile(), obj, error);
    }
#ifdef _WIN32
    const std::wstring target = credTarget(provider);
    const QByteArray utf8 = key.toUtf8();
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(target.c_str());
    cred.CredentialBlobSize = DWORD(utf8.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(utf8.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = const_cast<LPWSTR>(L"TechieVideoEditor");
    if (!CredWriteW(&cred, 0)) {
        if (error) *error = QStringLiteral("Windows Credential Manager rejected the key");
        return false;
    }
    return true;
#else
    QJsonObject obj = loadJson(fallbackStoreFile());
    obj.insert(provider, key);
    return saveJson(fallbackStoreFile(), obj, error);
#endif
}

QString read(const QString& provider)
{
    if (provider.isEmpty())
        return {};
    if (!testStoreFile().isEmpty())
        return loadJson(testStoreFile()).value(provider).toString();
#ifdef _WIN32
    const std::wstring target = credTarget(provider);
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &cred) || !cred)
        return {};
    const QString result = QString::fromUtf8(reinterpret_cast<const char*>(cred->CredentialBlob),
                                             int(cred->CredentialBlobSize));
    CredFree(cred);
    return result;
#else
    return loadJson(fallbackStoreFile()).value(provider).toString();
#endif
}

bool has(const QString& provider)
{
    return !read(provider).isEmpty();
}

void remove(const QString& provider)
{
    if (provider.isEmpty())
        return;
    if (!testStoreFile().isEmpty()) {
        QJsonObject obj = loadJson(testStoreFile());
        obj.remove(provider);
        saveJson(testStoreFile(), obj, nullptr);
        return;
    }
#ifdef _WIN32
    const std::wstring target = credTarget(provider);
    CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0);
#else
    QJsonObject obj = loadJson(fallbackStoreFile());
    obj.remove(provider);
    saveJson(fallbackStoreFile(), obj, nullptr);
#endif
}

} // namespace cloudkeys
